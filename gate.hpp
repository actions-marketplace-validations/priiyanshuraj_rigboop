#pragma once
#include "probe.hpp"
#include "feedback.hpp"
#include <charconv>
#include <sstream>
#include <ctime>

namespace rb {
// No live device access or code execution in the CI path. The trusted input
// is an external digest for a human-reviewed evidence file, never the PR.
struct Gate {
    fs::path root;
    Report &r;
    std::set<string> required;
    double mm=-1,deg=-1,hours=-1;
    string profile;
    Gate(fs::path dir,Report &report):root(std::move(dir)),r(report) {}
    static double number(const string &s) {
        double v=0;
        auto result=std::from_chars(s.data(),s.data()+s.size(),v);
        need(result.ec==std::errc() && result.ptr==s.data()+s.size() && std::isfinite(v),"Invalid numeric value");
        return v;
    }
    static bool nonempty(const J &v) {
        return v.is_string() && v.get_ref<const string&>().find_first_not_of(" \r\t\n")!=string::npos;
    }
    static bool sha(const string &s) {
        return s.size()==64 && s.find_first_not_of("0123456789abcdef")==string::npos;
    }
    void policy(const string &s) {
        if(s.empty())return;
        std::istringstream parts(s);string item;
        need(s.back()!=',',"Empty requirement");
        while(std::getline(parts,item,',')){
            need(item=="feedback"||item=="serial"||item=="probe"||item=="tracking"||item=="records"||item=="adjacent"||item=="collision-only",
                 "Unknown gate requirement");
            need(required.insert(item).second,"Duplicate requirement");
        }
    }
    string read(const string &file,const string &expected="") {
        need(!file.empty()&&file!="."&&file!=".."&&file.find('/')==string::npos&&
             file.find('\\')==string::npos&&file.find('\0')==string::npos,"Expected a plain filename");
        Fd f(::open((root/file).c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK));
        syscheck(f.fd>=0,"Cannot open release input "+file);
        struct stat st{};
        need(::fstat(f.fd,&st)==0 && S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<=64000000,
             "Expected a non-empty regular file up to 64 MB");
        string bytes(static_cast<size_t>(st.st_size),'\0');
        size_t n=0;
        while(n<bytes.size()){
            auto got=::read(f.fd,bytes.data()+n,bytes.size()-n);
            if(got<0&&errno==EINTR)continue;
            need(got>0,"Incomplete artifact read");n+=size_t(got);
        }
        char extra;
        need(::read(f.fd,&extra,1)==0,"Artifact changed during read");
        Hash h;h.add(bytes.data(),bytes.size());auto sum=h.finish();
        if(file=="rigboop-evidence.json")r.data["evidence_sha256"]=sum;
        if(!expected.empty()){
            need(sha(expected),"Invalid SHA-256 reference");
            if(sum!=expected)r.fail("gate.artifact",file+" differs from reviewed bytes");
        }
        return bytes;
    }
    void asset(const string &file,const J &sum) {
        auto s=sum.get<string>();need(sha(s),"Missing artifact fingerprint");read(file,s);
    }
    void motion(const J &v){
        auto &cols=v.at("joints"),&frames=v.at("frames");
        need(cols.is_array()&&!cols.empty()&&cols.size()<=256&&frames.is_array()&&frames.size()>=2&&frames.size()<=20000,
             "Expected 2 to 20000 reviewed frames and named joints");
        need(v.at("units")=="seconds, radians, metres","Unexpected motion units");
        string header="time_s";std::set<string> names{"time_s"};
        for(const auto &col:cols){
            string name=col.get<string>();
            need(!name.empty()&&names.insert(name).second&&name.find_first_of(",\r\n")==string::npos,"Invalid motion header");
            header+=","+name;
        }
        std::istringstream csv(read("motion.csv"));string line;
        auto next=[&](){
            need(bool(std::getline(csv,line)),"Incomplete motion.csv");
            if(!line.empty()&&line.back()=='\r')line.pop_back();
        };
        next();
        if(line!=header){r.fail("gate.motion","Joint names or order changed");return;}
        double previous=-1;
        for(size_t i=0;i<frames.size();++i){
            auto &row=frames.at(i),&q=row.at("q");
            double t=row.at("t").get<double>();
            need((i?t>previous:t==0)&&q.is_array()&&q.size()==cols.size(),"Invalid reviewed trajectory");
            previous=t;next();
            std::istringstream cells(line);string cell;
            for(size_t c=0;c<=q.size();++c){
                need(bool(std::getline(cells,cell,',')),"Missing motion column");
                const double expected=c?q.at(c-1).get<double>():t;
                if(number(cell)!=expected)r.fail("gate.motion","Row "+to_string(i+2)+" column "+to_string(c+1)+" changed");
            }
            need(cells.eof(),"Unexpected motion column");
        }
        if(std::getline(csv,line))r.fail("gate.motion","Extra rows after reviewed motion");
        r.checked("motion_binding");
    }
    void geometry(const J &v){
        auto &c=v.at("collision"),&s=c.at("scan"),&g=c.at("geometry");
        if(!s.is_object()||!g.is_object()){r.fail("gate.scan","Missing geometry or motion scan");return;}
        auto &cov=g.at("coverage");
        for(auto name:{"partial","unmodelled","collision","visual"})need(cov.at(name).is_array(),"Missing geometry coverage");
        if(!cov.at("partial").empty()||!cov.at("unmodelled").empty()||
           (cov.at("collision").empty()&&cov.at("visual").empty())||
           (required.count("collision-only")&&!cov.at("visual").empty()))r.fail("gate.coverage","Missing or disallowed geometry");
        if(required.count("adjacent")&&(g.at("include_adjacent")!=true||g.at("excluded_adjacent_pairs")!=0))
            r.fail("gate.coverage","Adjacent pairs were excluded");
        if(s.at("complete")!=true||!c.at("reason_unavailable").is_null()||c.at("box_pending")!=false||
           !g.at("geometry_pairs").is_number_integer()||g.at("geometry_pairs")<1||
           !s.at("samples").is_number_integer()||s.at("samples")<v.at("frames").size()||s.at("samples")>25000||
           s.at("max_step_mm")!=2||s.at("max_step_degrees")!=2)
            r.fail("gate.scan","Incomplete or unsupported scan");
        if(s.at("samples_with_contacts")!=0||!s.at("first").is_null()||c.at("current_contacts")!=J::array())
            r.fail("gate.contact","Contact recorded in pose or path");
        const auto &a=v.at("checks");
        if(a.at("positions")!="within declared limits"||a.at("over_speed")!=0||
           a.at("segments")!=v.at("frames").size()-1||a.at("missing_velocity")!=J::array())
            r.fail("gate.limits","Unverified limits or reported exceedance");
        r.checked("recorded_scan");
    }
    void serial(const J &v,const J &asset_id){
        auto &b=v.at("readback");
        if(b.at("notice")!="")r.fail("gate.serial","Pending or rejected device input");
        if(b.at("serial").is_null()&&b.at("calibration").is_null()&&!required.count("serial")&&!required.count("probe"))return;
        if(!b.at("serial").is_object()||!b.at("calibration").is_object()){
            r.fail("gate.serial","Need serial readings and calibration");return;
        }
        auto &bus=b.at("serial"), &cal=b.at("calibration");
        string ch=cal.at("sha256"),rh=bus.at("sha256");
        need(sha(ch)&&sha(rh),"Invalid serial reference");
        J baseline=parse(read("calibration.json",ch)),report=parse(read("readback.json",rh));
        validate_calibration(baseline);
        auto &checks=report.at("checks");
        if(report.at("schema_version")!=1||report.at("status")!="PASS"||report.at("exit_code")!=0||
           report.at("issues")!=J::object()||!checks.is_array()||
           std::find(checks.begin(),checks.end(),"live_calibration")==checks.end()||
           std::find(checks.begin(),checks.end(),"virtual_calibration")!=checks.end()||
           report.at("bus").at("source")!="serial"||bus.at("status")!="PASS"||bus.at("issues")!=J::array()||
           b.at("differences")!=J::array())r.fail("gate.serial","Serial result missing, simulated or failed");
        bool telemetry=report.contains("probe");
        if(required.count("probe")&&!telemetry)r.fail("gate.serial","A device probe is required");
        if(telemetry){
            auto &p=report.at("probe");
            if(p.at("asset")!=asset_id||p.at("calibration_digest")!=digest(baseline)||p.at("operation")!="read_only"||
               std::find(checks.begin(),checks.end(),"stationary_telemetry")==checks.end())
                r.fail("gate.serial","Probe identity, calibration or telemetry mismatch");
            double age=double(time(nullptr))-p.at("captured_unix").get<double>();
            if(age<0||(hours>=0&&age>hours*3600))r.fail("gate.age","Probe outside allowed time window");
        }
        auto &observed=report.at("bus").at("motors");
        need(observed.is_object()&&observed.size()==6,"Expected six motors");
        if(v.at("joints").size()!=6)r.fail("gate.serial","Expected six independent joints");
        for(string name:joints){
            if(std::find(v.at("joints").begin(),v.at("joints").end(),name)==v.at("joints").end())
                r.fail("gate.serial","Missing model joint "+name);
            auto &m=observed.at(name);
            if(telemetry)assess_motor(name,m,baseline,r);
            if(m.at("model")!=777||bus.at("motors").at(name).at("model")!=777)r.fail("gate.serial",name+" model or readings changed");
            for(string k:{"id","range_min","range_max","homing_offset"}){
                const auto &value=baseline.at(name).at(k);
                if(m.at(k)!=value||bus.at("motors").at(name).at(k)!=value||cal.at("motors").at(name).at(k)!=value)r.fail("gate.serial",name+" "+k+" mismatch");
            }
        }
        r.checked(telemetry?"probe_evidence":"serial_evidence");
    }
    void tracking(const J &v){
        auto &tr=v.at("tracking");
        if(tr.is_null()){
            if(required.count("tracking")||required.count("feedback")||!profile.empty()||deg>=0||mm>=0)r.fail("gate.tracking","Missing tracking data");
            return;
        }
        string fingerprint=tr.at("sha256").get<string>();need(sha(fingerprint),"Invalid measured CSV reference");
        auto trace=read("measured.csv",fingerprint);
        if(!profile.empty()){
            Feedback feedback(read_json(profile),r);
            need(feedback.csv==false&&trace.rfind("time_s,",0)==0,"Expected measured CSV");
            feedback.bytes(trace);
            need(feedback.axes.size()==v.at("joints").size()&&feedback.count==tr.at("samples")&&
                 std::abs(feedback.prev-feedback.start-v.at("frames").back().at("t").get<double>())<1e-6,
                 "Trace count, duration or joint count changed");
            for(auto &entry:tr.at("independent_joints")){
                auto name=entry.at("joint").get<string>();
                need(feedback.indices.count(name),"Profile joint set differs");
                auto unit=feedback.axes.at(feedback.indices.at(name)).unit;
                need((unit=="rad"&&entry.at("unit")=="deg")||(unit=="m"&&entry.at("unit")=="mm"),
                     "Studio comparisons require radians and metres");
            }
        }
        auto &stats=tr.at("independent_joints");
        need(stats.is_array()&&stats.size()==v.at("joints").size()&&tr.at("samples").is_number_integer()&&tr.at("samples")>=2,
             "Incomplete tracking statistics");
        for(size_t i=0;i<stats.size();++i){
            auto &d=stats.at(i);auto &unit=d.at("unit");
            need(d.at("joint")==v.at("joints").at(i)&&(unit=="deg"||unit=="mm"),"Invalid tracking joint or unit");
            const double limit=unit=="mm"?mm:deg, peak=d.at("max_abs").get<double>();
            need(peak>=0&&d.at("rmse").get<double>()>=0,"Invalid tracking error");
            if(limit<0||peak>limit)r.fail("gate.tracking","Joint "+to_string(i+1)+" exceeds or lacks a "+unit.get<string>()+" threshold");
        }
        r.checked("tracking_evidence");
    }
    void records(const J &e){
        const bool mandatory=required.count("records");
        std::set<string> titles={"Application risk assessment","Cell layout and safeguarding","Safety functions and stop tests",
            "Operating modes and isolation","Training and operating procedures","Independent assessment or certificate"};
        auto &docs=e.at("self_reported");
        need(docs.is_array()&&docs.size()==titles.size(),"Incomplete evidence register");
        if(e.at("open_actions")!="")r.fail("gate.records","Unresolved actions recorded");
        for(const auto &d:docs){
            auto title=d.at("title").get<string>();need(titles.erase(title)==1,"Invalid evidence category");
            auto &att=d.at("attachment"),&status=d.at("status");
            need(status=="Reviewed"||status=="Open issue"||status=="Unreviewed"||status=="Out of scope","Invalid document status");
            if(status=="Open issue"||(mandatory&&(status!="Reviewed"||att.is_null())))r.fail("gate.records",title+" requires review");
            if(!att.is_null())asset(att.at("name").get<string>(),att.at("sha256"));
        }
        r.checked(mandatory?"document_references":"open_issues");
    }
    void run(const string &pin){
        need(sha(pin),"Supply --pin with an independently reviewed evidence SHA-256");
        auto e=parse(read("rigboop-evidence.json"));
        if(r.data.at("evidence_sha256")!=pin){r.fail("gate.pin","Evidence differs from protected fingerprint");return;}
        r.checked("review_pin");
        auto &v=e.at("review");
        need(e.at("schema")=="rigboop.evidence.1"&&v.at("schema")=="rigboop.review.1","Unsupported evidence schema");
        if(!nonempty(e.at("asset"))||!nonempty(e.at("configuration"))||!nonempty(e.at("owner"))||v.at("model_source")!="local")
            r.fail("gate.identity","Need local URDF, asset, configuration and review owner");
        if(hours>=0){
            auto stamp=e.at("created_utc").get<string>();std::tm tm{};
            auto tail=strptime(stamp.c_str(),"%Y-%m-%dT%H:%M:%S",&tm);
            need(tail&&strlen(tail)==5&&tail[0]=='.'&&tail[4]=='Z'&&std::string(tail+1,3).find_first_not_of("0123456789")==string::npos,"Invalid evidence time");
            double age=difftime(time(nullptr),timegm(&tm));
            if(age<0||age>hours*3600)r.fail("gate.age","Export timestamp outside allowed window");
            r.checked("export_age");
        }
        asset("robot.urdf",v.at("urdf_sha256"));
        need(v.at("stl_files").is_array()&&v.at("stl_files").size()<=1000,"Invalid mesh inventory");
        for(auto &mesh:v.at("stl_files"))asset(mesh.at("file").get<string>(),mesh.at("sha256"));
        r.checked("model_binding");
        if(!v.at("rig_comparison").is_null()&&v.at("rig_comparison").at("problems")!=J::array())r.fail("gate.rig","Reported rig mismatch");
        if(required.count("feedback"))need(!profile.empty(),"Supply an independently maintained --profile");
        motion(v);geometry(v);serial(v,e.at("asset"));tracking(v);records(e);
        if(r.data.contains("feedback"))r.match("gate.identity","asset",e.at("asset"),r.data.at("feedback").at("asset"));
    }
};
} // namespace rb
