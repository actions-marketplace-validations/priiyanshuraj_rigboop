#pragma once
#include "deployment.hpp"
namespace rb {
inline void demo(const string &fault,Report &r,const fs::path &output={}) {
    const std::set<string> faults{"","offset","limit","timeout","wrong-id","checksum","model","status","short"};
    need(faults.count(fault),"Unknown demo fault");
    J cal=J::object(),names=J::array(),motors=J::array();
    int id=0;
    for (string name:joints) {
        names.push_back(name+".pos");
        motors.push_back({{"name",name},{"id",++id}});
        cal[name]={{"id",id},{"drive_mode",0},{"homing_offset",id==2?-120:0},
                   {"range_min",250},{"range_max",3750}};
    }
    char tmp[]="/tmp/rigboop-XXXXXX";
    syscheck(mkdtemp(tmp)!=nullptr,"Temporary demo directory");
    struct Cleanup {
        fs::path p;
        ~Cleanup(){std::error_code e;fs::remove_all(p,e);}
    } cleanup{tmp};
    fs::path root=tmp;
    fs::create_directories(root/"data");
    fs::create_directories(root/"meta");
    J feature={{"shape",J::array({6})},{"dtype","float32"},{"names",names}};
    J metadata={{"codebase_version","v3.0"},{"robot_type","so101_follower"},{"fps",30},
                {"total_frames",8},{"total_episodes",2},{"features",{{state,feature},{action,feature}}}};
    create_new(root/"meta/info.json",metadata.dump());
    {
        Database db;
        Query q;
        string sql="COPY (SELECT i AS \"index\", i//4 AS episode_index, i%4 AS frame_index, "
            "(i%4/30)::FLOAT AS \"timestamp\", [i,i,i,i,i,i]::FLOAT[] AS \"observation.state\", "
            "[i,i,i,i,i,i]::FLOAT[] AS action FROM range(8) t(i)) TO '"+string(tmp)+
            "/data/sample.parquet' (FORMAT PARQUET)";
        if (duckdb_query(db.conn,sql.c_str(),&q.result)!=DuckDBSuccess)
            throw std::runtime_error(duckdb_result_error(&q.result));
    }
    Recording rec;
    rec.scan(root,r);
    J config={{"type","act"},{"input_features",{{state,{{"shape",{6}},{"type","STATE"}}}}},
              {"output_features",{{action,{{"shape",{6}},{"type","ACTION"}}}}}};
    policy(config,rec,r);
    J rig={{"robot_type","so101_follower"},{"robot_id","virtual"},{"use_degrees",false},
           {"fps",30},{"cameras",J::object()},{"joints",motors}};
    hardware(rig,cal,rec,r);
    if (!output.empty()) {
        need(r.ok(),"Generated fixture did not pass checks");
        need(fs::create_directory(output),"Choose a new directory for the sample");
        create_new(output/".rigboop-sample","Synthetic fixture. Never use to configure a robot.\n");
        fs::create_directory(output/"meta");
        fs::create_directory(output/"data");
        fs::copy_file(root/"data/sample.parquet",output/"data/sample.parquet");
        create_new(output/"meta/info.json",metadata.dump(2)+"\n");
        create_new(output/"config.json",config.dump(2)+"\n");
        create_new(output/"rig.json",rig.dump(2)+"\n");
        create_new(output/"calibration.json",cal.dump(2)+"\n");
        r.data["sample"]=output.string();
        r.data["mode"]="synthetic";
        r.checked("sample_created");
        return;
    }
    int master,slave;
    syscheck(openpty(&master,&slave,nullptr,nullptr,nullptr)==0,"Create virtual terminal");
    Fd host(master),client(slave);
    char path[256]{};
    need(ttyname_r(slave,path,sizeof(path))==0,"Cannot locate virtual terminal");
    std::atomic_bool stop=false;
    std::atomic_int count=0;
    std::exception_ptr peer_error;
    std::thread peer([&] {
        try {
            while (!stop) {
                pollfd p{master,POLLIN,0};
                if (poll(&p,1,20)<=0) continue;
                Bytes cmd(8);
                transfer(master,cmd,false);
                int mid=cmd[2],addr=cmd[5],size=cmd[6];
                need(cmd==request(mid,addr,size),"Unexpected command on virtual bus");
                ++count;
                string problem=mid==3?fault:"";
                if (problem=="timeout") continue;
                Bytes response{255,255,Byte(problem=="wrong-id"?4:mid),Byte(size+2),Byte(problem=="status")};
                auto append=[&](int x){response.push_back(Byte(x));response.push_back(Byte(x>>8));};
                if (addr==3) append(problem=="model"?2825:777);
                if (addr==9) {append(250);append(problem=="limit"?3749:3750);}
                if (addr==31) append(mid==2?0x878:(problem=="offset"?7:0));
                response.push_back(checksum(response));
                if (problem=="short") response.pop_back();
                if (problem=="checksum") response.back()^=1;
                transfer(master,response,true);
            }
        } catch (...) {peer_error=std::current_exception();}
    });
    std::exception_ptr reader_error;
    try { inspect(path,cal,r,true); } catch (...) {reader_error=std::current_exception();}
    stop=true;
    peer.join();
    r.data["bus"]["read_requests"]=count.load();
    if (peer_error) std::rethrow_exception(peer_error);
    if (reader_error) std::rethrow_exception(reader_error);
}
} // namespace rb
