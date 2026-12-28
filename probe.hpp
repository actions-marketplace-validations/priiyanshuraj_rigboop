#pragma once
#include "deployment.hpp"
#include <ctime>
namespace rb {
inline void assess_motor(const string &name,const J &m,const J &cal,Report &r) {
    for(string k:{"id","homing_offset","range_min","range_max"})
        r.match("serial."+k,name,cal.at(name).at(k),m.at(k));
    r.match("serial.model",name,777,m.at("model"));
    const int position=integer(m.at("position_ticks"),0,65535,"position");
    if(position<m.at("range_min").get<int>()||position>m.at("range_max").get<int>())
        r.fail("serial.position",name+" outside the stored position range");
    if(integer(m.at("mode"),0,255,"mode")!=0)r.fail("serial.mode",name+" not in position mode");
    if(integer(m.at("torque"),0,255,"torque")!=0)r.fail("serial.torque",name+" torque register is nonzero");
    if(integer(m.at("moving"),0,255,"moving")!=0)r.fail("serial.moving",name+" reports movement");
    int temp=integer(m.at("temperature_raw"),0,255,"temperature");
    int maxT=integer(m.at("max_temperature_raw"),1,255,"temperature limit");
    int low=integer(m.at("min_voltage_raw"),1,255,"minimum voltage");
    int high=integer(m.at("max_voltage_raw"),low+1,255,"maximum voltage");
    int v=integer(m.at("voltage_raw"),0,255,"voltage");
    if(temp>=maxT)r.fail("serial.temperature",name+" at or above configured limit");
    if(v<low||v>high)r.fail("serial.voltage",name+" outside configured voltage band");
}
inline void probe(const string &port,const string &asset,const string &path,
                  const string &reference,int tolerance,bool test,Report &r) {
    need(env("GITHUB_ACTIONS","").empty(),"Read devices locally, outside GitHub Actions");
    need(!asset.empty()&&asset.size()<=120&&asset.find_first_not_of(" \r\t\n")!=string::npos,
         "Supply --asset with the station ID");
    need(!port.empty()&&!path.empty(),"Supply --port and --calibration");
    auto device=fs::canonical(port).string();
    auto matches=[&](const string &prefix){
        return device.rfind(prefix,0)==0&&device.size()>prefix.size()&&
               device.find_first_not_of("0123456789",prefix.size())==string::npos;
    };
    need(test?matches("/dev/pts/"):(matches("/dev/ttyUSB")||matches("/dev/ttyACM")),
         "Expected an explicit dedicated USB or ACM port");
    need(!fs::exists(fs::canonical(path).parent_path()/".rigboop-sample"),"Refusing sample calibration");
    auto cal=read_json(path);validate_calibration(cal);
    auto source=test?"virtual":"serial";
    auto fingerprint=digest(cal);
    J prior;
    if(!reference.empty()){
        prior=read_json(reference);
        need(prior.at("status")=="PASS"&&prior.at("exit_code")==0&&prior.at("issues")==J::object()&&
             prior.at("probe").at("asset")==asset&&prior.at("probe").at("calibration_digest")==fingerprint&&
             prior.at("bus").at("source")==source&&prior.at("bus").at("motors").size()==6,
             "Reference must be a passing probe of the same asset, source and calibration");
        for(string name:joints)integer(prior.at("bus").at("motors").at(name).at("position_ticks"),0,4095,"reference position");
    }
    r.data["probe"]={{"asset",asset},{"captured_unix",time(nullptr)},{"calibration_digest",fingerprint},
                     {"source_verified",false},{"operation","read_only"}};
    auto &bus=r.data["bus"];
    bus={{"source",source},{"motors",J::object()}};
    Port bus_port(device);
    int id=0;
    for(string name:joints){
        auto model=word(bus_port.read_block(++id,3,2));
        if(model!=777){r.match("serial.model",name,777,model);return;}
        // STS3215 register map. No broadcast, sync write, torque or move instruction.
        auto limits=bus_port.read_block(id,9,7);
        auto config=bus_port.read_block(id,31,3);
        auto torque=bus_port.read_block(id,40,1);
        auto sensor=bus_port.read_block(id,56,8);
        auto moving=bus_port.read_block(id,66,1);
        int raw=word(config);
        need(raw<=4095,"Invalid homing offset on "+name);
        J m={{"id",id},{"model",model},{"range_min",word(limits)},{"range_max",word(limits,2)},
             {"homing_offset",(raw&2048)?-(raw&2047):raw},{"mode",config[2]},{"torque",torque[0]},
             {"position_ticks",word(sensor)},{"moving",moving[0]},{"temperature_raw",sensor[7]},
             {"voltage_raw",sensor[6]},{"max_temperature_raw",limits[4]},
             {"max_voltage_raw",limits[5]},{"min_voltage_raw",limits[6]}};
        bus["motors"][name]=m;
        assess_motor(name,m,cal,r);
        if(!prior.is_null()){
            int delta=word(sensor)-prior.at("bus").at("motors").at(name).at("position_ticks").get<int>();
            r.data["probe"]["fixture_delta_ticks"][name]=delta;
            if(std::abs(delta)>tolerance)r.fail("serial.fixture",name+" changed by "+to_string(delta)+" ticks");
        }
    }
    bus["read_requests"]=36;
    r.checked(test?"virtual_calibration":"live_calibration");
    r.checked(test?"virtual_telemetry":"stationary_telemetry");
    if(!prior.is_null())r.checked("fixture_repeatability");
}
} // namespace rb
