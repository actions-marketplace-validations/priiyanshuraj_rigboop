#pragma once
#include "native.hpp"
#include <duckdb.h>
#include <map>
#include <limits>
#include <climits>

namespace rb {
struct Query {
    duckdb_prepared_statement statement=nullptr;
    duckdb_result result{};
    ~Query() { duckdb_destroy_result(&result); duckdb_destroy_prepare(&statement); }
};
struct Database {
    duckdb_database db=nullptr;
    duckdb_connection conn=nullptr;
    Database() {
        duckdb_config config=nullptr;
        need(duckdb_create_config(&config)==DuckDBSuccess,"Cannot create database config");
        for (auto k : {"autoinstall_known_extensions","autoload_known_extensions","allow_community_extensions"})
            need(duckdb_set_config(config,k,"false")==DuckDBSuccess,"Cannot configure DuckDB");
        duckdb_set_config(config,"threads","1");
        auto result=duckdb_open_ext(nullptr,&db,config,nullptr);
        duckdb_destroy_config(&config);
        need(result==DuckDBSuccess && duckdb_connect(db,&conn)==DuckDBSuccess,"Cannot start local reader");
    }
    ~Database() { duckdb_disconnect(&conn); duckdb_close(&db); }
    void execute(Query &q,const char *sql,const string &name) {
        need(name.find_first_of("*?[]")==string::npos,"Use a local path without glob characters");
        if (duckdb_prepare(conn,sql,&q.statement)!=DuckDBSuccess)
            throw std::runtime_error(duckdb_prepare_error(q.statement));
        need(duckdb_bind_varchar(q.statement,1,name.c_str())==DuckDBSuccess,"Cannot bind local path");
        if (duckdb_execute_prepared_streaming(q.statement,&q.result)!=DuckDBSuccess)
            throw std::runtime_error(duckdb_result_error(&q.result));
    }
};
struct Chunk {
    duckdb_data_chunk data;
    ~Chunk(){ duckdb_destroy_data_chunk(&data); }
};
struct Column {
    duckdb_vector v;
    bool valid(idx_t row) const {
        auto mask=duckdb_vector_get_validity(v);
        return !mask || duckdb_validity_row_is_valid(mask,row);
    }
    template<typename T> T get(idx_t row) const {
        return static_cast<T*>(duckdb_vector_get_data(v))[row];
    }
};
struct Range {
    double lo=INFINITY,hi=-INFINITY;
    void add(double x) { lo=std::min(lo,x); hi=std::max(hi,x); }
    J json() const { return std::isfinite(lo)?J::array({lo,hi}):J::array({nullptr,nullptr}); }
};
struct Trace {
    int64_t n=0;
    double last=NAN;
};
inline J cameras(const J &features) {
    J out=J::object();
    for (auto &[name,f] : features.items()) {
        auto dtype=f.value("dtype","");
        if (dtype!="video" && dtype!="image") continue;
        auto axes=f.value("names",J::array({"height","width","channels"}));
        const auto &shape=f.at("shape");
        need(axes.is_array() && axes.size()==3 && shape.size()==3,"Invalid camera axes: "+name);
        for (string axis : {"height","width","channels"}) {
            auto pos=std::find(axes.begin(),axes.end(),axis);
            need(pos!=axes.end(),"Missing camera axis: "+name);
            out[name].push_back(integer(shape.at(pos-axes.begin()),1,INT_MAX,name));
        }
    }
    return out;
}
struct Peak {
    double value=-1;
    int64_t episode=-1,frame=-1;
};
struct Recording {
    std::vector<double> prior;
    std::vector<Peak> peaks;
    double max_step=-1;
    void step(size_t joint,double value,int64_t episode,int64_t frame,Report &r) {
        const double prev=prior[joint];
        prior[joint]=value;
        if (!std::isfinite(prev) || !std::isfinite(value)) return;
        double delta=std::abs(value-prev);
        need(std::isfinite(delta),"Action step overflow");
        if (delta>peaks[joint].value) peaks[joint]={delta,episode,frame};
        if (max_step>=0 && delta>max_step) {
            const J &order=names.at(action);
            string label=order.is_array()?order.at(joint).get<string>():to_string(joint);
            r.fail("action.step",label+" episode "+to_string(episode)+" frame "+to_string(frame)+
                   " step "+J(delta).dump()+" > "+J(max_step).dump());
        }
    }

    J info,views,names=J::object(),ranges=J::object();
    std::vector<fs::path> shards;
    std::map<string,std::vector<Range>> limits;
    std::map<int64_t,Trace> traces;
    int64_t count=0,previous=-1;
    int expected_episodes=0;
    double fps=0;
    void scan(const fs::path &root,Report &r) {
        info=read_json(root/"meta/info.json");
        auto release=info.at("codebase_version").get<string>();
        if (!release.empty() && release[0]=='v') release.erase(0,1);
        need(release.rfind("2.",0)==0 || release.rfind("3.",0)==0,"Expected LeRobot v2 or v3");
        expected_episodes=integer(info.at("total_episodes"),1,INT_MAX,"episode count");
        need(info.at("total_frames").is_number_integer() && info.at("total_frames")>0,"Invalid frame count");
        need(info.at("fps").is_number() && info.at("fps")>0,"Invalid fps");
        fps=info.at("fps");
        const auto &features=info.at("features");
        views=cameras(features);
        for (string k : {state,action}) {
            const auto &f=features.at(k);
            need(f.at("shape").size()==1,"Expected position vector: "+k);
            auto width=integer(f.at("shape").at(0),1,65536,k);
            limits[k].resize(width);
            names[k]=f.value("names",J(nullptr));
            if (!names[k].is_null()) {
                need(names[k].is_array() && names[k].size()==size_t(width),"Invalid names: "+k);
                std::set<string> seen;
                for (const auto &n : names[k])
                    need(n.is_string() && n!="" && seen.insert(n.get<string>()).second,"Bad joint names: "+k);
            }
        }
        for (const auto &e : fs::recursive_directory_iterator(root/"data"))
            if (e.is_regular_file() && e.path().extension()==".parquet") shards.push_back(e.path());
        need(!shards.empty(),"No data Parquet shards");
        std::sort(shards.begin(),shards.end());
        prior.assign(limits.at(action).size(),NAN);
        peaks.resize(prior.size());
        Database db;
        for (const auto &file : shards) read_shard(db,file,r);
        r.match("count.frames","frames",info.at("total_frames"),count);
        r.match("count.episodes","episodes",expected_episodes,traces.size());
        J lengths=J::object();
        for (auto &[ep,t] : traces) lengths[to_string(ep)]=t.n;
        for (auto &[k,vec] : limits) for (auto &item : vec) ranges[k].push_back(item.json());
        r.data["dataset"]={{"frames",count},{"episodes",traces.size()},{"shards",shards.size()},
            {"robot_type",info.value("robot_type",J(nullptr))},{"fps",info.at("fps")},
            {"episode_lengths",lengths},{"names",names},{"ranges",ranges},{"cameras_hwc",views}};
        auto &summary=r.data["dataset"]["peak_action_steps"];
        summary=J::array();
        for (size_t i=0;i<peaks.size();++i) {
            auto &p=peaks[i];
            if (p.value<0) summary.push_back(nullptr);
            else summary.push_back({{"step",p.value},{"episode",p.episode},{"frame",p.frame}});
        }
        r.checked("dataset");
        if (max_step>=0) {
            r.data["max_step"]=max_step;
            if (std::any_of(peaks.begin(),peaks.end(),[](const Peak &p){return p.value<0;}))
                r.fail("action.no_pairs","Need consecutive frames in at least one episode");
            r.checked("action_step");
        }
    }
    void read_shard(Database &db,const fs::path &file,Report &r) {
        Query q;
        db.execute(q,"SELECT \"index\", episode_index, frame_index, \"timestamp\", "
                     "\"observation.state\", action FROM read_parquet(?, hive_partitioning=false)",
                   fs::canonical(file).string());
        for (int i=0;i<3;++i)
            need(duckdb_column_type(&q.result,i)==DUCKDB_TYPE_BIGINT,"Expected int64 LeRobot indices");
        auto tt=duckdb_column_type(&q.result,3);
        need(tt==DUCKDB_TYPE_FLOAT || tt==DUCKDB_TYPE_DOUBLE,"Expected floating timestamps");
        bool doubles[2]{};
        for (int i=0;i<2;++i) {
            const string k=i?action:state;
            need(duckdb_column_type(&q.result,i+4)==DUCKDB_TYPE_LIST,"Expected a list: "+k);
            auto type=duckdb_column_logical_type(&q.result,i+4);
            auto child=duckdb_list_type_child_type(type);
            auto kind=duckdb_get_type_id(child);
            duckdb_destroy_logical_type(&child);
            duckdb_destroy_logical_type(&type);
            need(kind==DUCKDB_TYPE_FLOAT || kind==DUCKDB_TYPE_DOUBLE,"Expected floating values: "+k);
            doubles[i]=kind==DUCKDB_TYPE_DOUBLE;
            r.match("vector.dtype",k,info.at("features").at(k).at("dtype"),doubles[i]?"float64":"float32");
        }
        while (true) {
            Chunk chunk{duckdb_fetch_chunk(q.result)};
            if (!chunk.data) break;
            auto col=[&](int n){return Column{duckdb_data_chunk_get_vector(chunk.data,n)};};
            Column index=col(0),episodes=col(1),frames=col(2),time=col(3);
            Column values[]={col(4),col(5)};
            Column inner[]={{duckdb_list_vector_get_child(values[0].v)},
                            {duckdb_list_vector_get_child(values[1].v)}};
            for (idx_t i=0;i<duckdb_data_chunk_get_size(chunk.data);++i,++count) {
                auto where=[&]{return file.filename().string()+" row "+to_string(count);};
                if (!index.valid(i) || index.get<int64_t>(i)!=count) r.fail("index.global",where());
                const int64_t ep=episodes.valid(i)?episodes.get<int64_t>(i):-1;
                if (ep<0 || ep>=expected_episodes) {r.fail("index.episode",where());std::fill(prior.begin(),prior.end(),NAN);continue;}
                if (ep!=previous && traces.count(ep)) r.fail("episode.fragmented",where());
                if (ep!=previous) std::fill(prior.begin(),prior.end(),NAN);
                previous=ep;
                Trace &trace=traces[ep];
                if (!frames.valid(i) || frames.get<int64_t>(i)!=trace.n) {
                    r.fail("index.frame",where());
                    std::fill(prior.begin(),prior.end(),NAN);
                }
                double t=time.valid(i)?(tt==DUCKDB_TYPE_FLOAT?time.get<float>(i):time.get<double>(i)):NAN;
                if (!std::isfinite(t)||t<0) {r.fail("time.invalid",where());t=NAN;}
                else if (std::isfinite(trace.last)) {
                    double dt=t-trace.last;
                    if (dt<=0) r.fail("time.order",where());
                    else if (std::abs(dt*fps-1)>0.5) r.fail("time.cadence",where());
                }
                trace.last=t; ++trace.n;
                for (int j=0;j<2;++j) {
                    string k=j?action:state;
                    auto &bounds=limits.at(k);
                    auto entry=values[j].valid(i)?values[j].get<duckdb_list_entry>(i):duckdb_list_entry{0,0};
                    if (entry.length!=bounds.size()) {
                        r.fail("vector.width",where()+" "+k);
                        if (j) std::fill(prior.begin(),prior.end(),NAN);
                        continue;
                    }
                    auto size=duckdb_list_vector_get_size(values[j].v);
                    need(entry.offset<=size && entry.length<=size-entry.offset,"Invalid list offsets");
                    for (size_t z=0;z<bounds.size();++z) {
                        auto p=entry.offset+z;
                        double x=inner[j].valid(p)?(doubles[j]?inner[j].get<double>(p):inner[j].get<float>(p)):NAN;
                        if (j) step(z,x,ep,trace.n-1,r);
                        if (!std::isfinite(x)) r.fail("vector.invalid",where()+" "+k+"["+to_string(z)+"]");
                        else bounds[z].add(x);
                    }
                }
            }
        }
        if (auto error=duckdb_result_error(&q.result)) throw std::runtime_error(error);
    }
};
} // namespace rb
