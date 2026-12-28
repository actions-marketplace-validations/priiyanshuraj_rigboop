#pragma once
#include "deployment.hpp"
#include <charconv>
#include <chrono>
#include <poll.h>
#include <sstream>

namespace rb {
// A hardware adapter supplies observations, never motor commands. Joint order
// may vary between messages, but the controller must report the entire set.
struct Feedback {
    Report &r;
    struct Axis {
        string name,unit;
        double lo,hi,speed,previous=0,peak=0,low=INFINITY,high=-INFINITY;
    };
    std::vector<Axis> axes;
    std::map<string,size_t> indices;
    std::vector<string> header;
    int count=0,min_count;
    double gap,prev=0,start=0,max_gap=0;
    string asset;
    bool csv=false;
    static double numeric(const J &x){
        need(x.is_number()&&std::isfinite(x.get<double>()),"Expected a finite number");return x.get<double>();
    }
    static double decimal(const string &s){
        double d=0;auto e=std::from_chars(s.data(),s.data()+s.size(),d);
        need(e.ec==std::errc()&&e.ptr==s.data()+s.size()&&std::isfinite(d),"Invalid feedback CSV value");return d;
    }
    Feedback(const J &profile,Report &report):r(report){
        need(profile.at("schema")=="rigboop.feedback.1","Expected rigboop.feedback.1");
        asset=profile.at("asset").get<string>();
        need(asset.size()<=120&&asset.find_first_not_of(" \t\r\n")!=string::npos,"Specify the asset ID");
        min_count=integer(profile.at("min_samples"),2,1000000,"min_samples");
        gap=numeric(profile.at("max_gap_ms"));need(gap>0,"Set max_gap_ms above zero");
        const auto &list=profile.at("joints");
        need(list.is_array()&&list.size()>0&&list.size()<=1024,"Expected 1 to 1024 joints");
        for(auto &d:list){
            string name=d.at("name"),unit=d.at("unit");
            need(!name.empty()&&name.size()<=180&&name!="time_s"&&name.find_first_of(",\r\n")==string::npos&&
                 indices.emplace(name,axes.size()).second,"Invalid or duplicate joint name");
            need(unit=="rad"||unit=="m"||unit=="deg"||unit=="mm"||unit=="ticks","Unsupported feedback unit");
            bool continuous=d.value("continuous",false);
            double lo=continuous?-INFINITY:numeric(d.at("min")),hi=continuous?INFINITY:numeric(d.at("max"));
            double speed=numeric(d.at("max_speed"));
            need(hi>=lo&&speed>=0&&(!continuous||(!d.contains("min")&&!d.contains("max"))),"Invalid joint bounds");
            axes.push_back({name,unit,lo,hi,speed});
        }
        r.data["feedback"]={{"asset",asset},{"profile_digest",digest(profile)},{"source_verified",false}};
    }
    static std::vector<string> split(const string &s){
        need(!s.empty()&&s.back()!=',',"Empty CSV field");
        std::vector<string> v;std::istringstream in(s);string field;
        while(std::getline(in,field,',')){need(v.size()<1025,"Too many columns");v.push_back(field);}
        return v;
    }
    void consume(string line){
        need(line.size()<1048576&&count<1000000,"Feedback input limit reached");
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(!count&&header.empty()&&line.rfind("time_s,",0)==0){
            header=split(line);header.erase(header.begin());csv=true;
            need(header.size()==axes.size(),"Wrong CSV joint count");return;
        }
        double time=0;
        std::vector<double> positions;
        std::vector<string> names;
        if(csv){
            auto values=split(line);time=decimal(values.front());names=header;
            for(size_t k=1;k<values.size();k++)positions.push_back(decimal(values[k]));
        }else{
            auto msg=parse(line);
            time=numeric(msg.at("time_s"));
            if(msg.contains("asset"))need(msg.at("asset")==asset,"Feedback asset ID mismatch");
            names=msg.at("name").get<std::vector<string>>();
            need(msg.at("position").is_array(),"Expected a position array");
            for(auto &value:msg.at("position"))positions.push_back(numeric(value));
            if(msg.contains("fault")&&msg.at("fault")!=false)r.fail("feedback.fault","Device fault at sample "+to_string(count+1));
            if(msg.contains("unit")){
                const auto &units=msg.at("unit");
                need(units.is_array()&&units.size()==names.size(),"Invalid unit array");
                for(size_t i=0;i<names.size();i++)
                    need(indices.count(names[i])&&units.at(i)==axes[indices.at(names[i])].unit,"Feedback units differ from profile");
            }
        }
        need(names.size()==axes.size()&&positions.size()==names.size(),"Incomplete or extra joints at sample "+to_string(count+1));
        need(time>=0&&(!count||time>prev),"Timestamps must increase");
        if(!count)start=time;
        double dt=time-prev;
        if(count){
            max_gap=std::max(max_gap,dt*1000);
            if(dt*1000>gap+1e-6)r.fail("feedback.gap","Gap before sample "+to_string(count+1)+" is "+to_string(dt*1000)+" ms");
        }
        std::set<size_t> seen;
        for(size_t k=0;k<names.size();k++){
            auto it=indices.find(names[k]);
            need(it!=indices.end()&&seen.insert(it->second).second,"Unknown or duplicate joint at sample "+to_string(count+1));
            auto &a=axes[it->second];double value=positions[k];
            if(value<a.lo||value>a.hi)
                r.fail("feedback.position",a.name+" at "+to_string(time)+" s: "+to_string(value)+" "+a.unit);
            if(count){
                double speed=std::abs(value-a.previous)/dt;
                need(std::isfinite(speed),"Invalid derived speed");
                a.peak=std::max(a.peak,speed);
                if(speed>a.speed+1e-10)r.fail("feedback.speed",a.name+" at "+to_string(time)+" s: "+to_string(speed)+" "+a.unit+"/s");
            }
            a.low=std::min(a.low,value);a.high=std::max(a.high,value);a.previous=value;
        }
        prev=time;++count;
    }
    void finish(){
        need(count>=min_count,"Too few samples for this hardware profile");
        auto &out=r.data["feedback"];
        out["samples"]=count;out["duration_s"]=prev-start;out["max_gap_ms"]=max_gap;
        for(const auto &a:axes)out["joints"][a.name]={{"unit",a.unit},{"min",a.low},{"max",a.high},{"peak_speed",a.peak}};
        r.checked("joint_feedback");r.checked("sample_timing");
    }
    void bytes(const string &data){
        std::istringstream in(data);string line;
        while(std::getline(in,line))consume(line);
        finish();
    }
    void stream(int timeout_ms){
        using namespace std::chrono;
        string line;char buf[8192];
        auto deadline=steady_clock::now()+milliseconds(timeout_ms);
        while(true){
            auto left=duration_cast<milliseconds>(deadline-steady_clock::now()).count();
            pollfd fd{STDIN_FILENO,POLLIN,0};
            need(left>0&&poll(&fd,1,int(left))>0,"Feedback stream timed out");
            auto n=::read(STDIN_FILENO,buf,sizeof(buf));
            syscheck(n>=0,"Feedback read");
            if(!n)break;
            for(ssize_t k=0;k<n;k++){
                if(buf[k]=='\n'){
                    consume(line);line.clear();deadline=steady_clock::now()+milliseconds(timeout_ms);
                }else{need(line.size()<1048576,"Feedback line too long");line.push_back(buf[k]);}
            }
        }
        if(!line.empty())consume(line);
        finish();
    }
};
} // namespace rb
