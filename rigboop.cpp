#include "virtual.hpp"
#include "reporting.hpp"
#include <sstream>
#include "gate.hpp"
#include "cell-example.hpp"
extern "C" const char rb_studio_begin[], rb_studio_end[];
asm(".pushsection .rodata\nrb_studio_begin:\n.incbin \"build/native/studio.html\"\nrb_studio_end:\n.popsection");

namespace rb {
struct Options {
    string command,root=".";
    std::map<string,string> paths;
    string port,fault,required;
    double max_step=-1;
    bool live=false,ci=false,test_pty=false;
};
const string help=string("Rigboop ")+version+R"( | Native LeRobot preflight for Linux x86-64
  rigboop monitor PROFILE.json [--input LOG.csv|LOG.jsonl] [--timeout-ms N]
  rigboop discover
  rigboop probe --asset ID --port DEVICE --calibration FILE [--reference JSON --max-ticks N]
  rigboop demo [--fault offset|limit|model|status|wrong-id|timeout|short|checksum]
  rigboop studio
  rigboop example-cell NEW_DIRECTORY
  rigboop gate CELL_DIR --pin SHA256 [--profile PROFILE.json]
             [--require feedback,serial,probe,tracking,records,adjacent,collision-only]
             [--max-mm N] [--max-deg N] [--max-age-hours N]
  rigboop init NEW_DIRECTORY
  rigboop doctor [PROJECT]
  rigboop snapshot [PROJECT]
  rigboop diff BEFORE.json AFTER.json
  rigboop analyze [PROJECT] [--dataset DIR] [--model PATH] [--rig FILE]
                  [--calibration FILE] [--live [--port DEVICE]] [--ci]
                  [--weights FILE] [--baseline FILE] [--require CHECKS] [--max-step NUMBER]
  rigboop calibration FILE [--live [--port DEVICE]]
  rigboop scan DATASET [--max-step NUMBER]
  rigboop model DATASET --model CONFIG [--weights FILE]
  rigboop verify DATASET --model CONFIG --rig FILE --calibration FILE [--weights FILE]
  rigboop lock|check   (verify arguments) --baseline FILE

Use --json or --markdown for reports. Exit 0 pass, 1 mismatch, 2 input or communication error.
Local paths only. Live mode reads SO-101 registers on a dedicated adapter.
)";
Options arguments(int argc,char **argv) {
    Options o;
    o.command=argv[1];
    auto cmd=o.command;
    bool project=cmd=="analyze",file=cmd=="calibration",verify=cmd=="verify"||cmd=="check"||cmd=="lock";
    need(cmd=="monitor"||cmd=="probe"||cmd=="studio"||cmd=="gate"||cmd=="example-cell"||cmd=="snapshot"||cmd=="diff"||cmd=="init"||cmd=="doctor"||project||file||verify||cmd=="scan"||cmd=="model"||cmd=="discover"||cmd=="demo","Unknown command");
    std::set<string> seen;
    bool positional=false,end=false;
    for(int i=2;i<argc;++i) {
        string a=argv[i];
        if (!end && a=="--") {end=true;continue;}
        if (end || a.rfind("-",0)!=0) {
            need(!a.empty(),"Empty file or directory");
            if (cmd=="diff") {
                need(!o.paths.count("after"),"Expected exactly two calibration files");
                o.paths[positional?"after":"before"]=a;
                positional=true;
                continue;
            }
            need(!positional && cmd!="probe" && cmd!="studio" && cmd!="discover" && cmd!="demo","Unexpected argument "+a);
            positional=true;
            if (cmd=="monitor"||cmd=="gate"||cmd=="example-cell"||project || cmd=="snapshot" || cmd=="init" || cmd=="doctor") o.root=a;
            else o.paths[file?"calibration":"dataset"]=a;
            continue;
        }
        need(seen.insert(a).second,"Duplicate flag "+a);
        if (a=="--json" || a=="--markdown") continue;
        if (a=="--live" && (project||file)) {o.live=true;continue;}
        if (a=="--test-pty" && cmd=="probe"){o.test_pty=true;continue;}
        if (a=="--ci" && project) {o.ci=true;continue;}
        need(i+1<argc,"Missing value or unknown flag "+a);
        string value=argv[++i];
        need(!value.empty() && value.rfind("--",0)!=0,"Missing value for "+a);
        if (cmd=="monitor" && (a=="--input"||a=="--timeout-ms")) o.paths[a.substr(2)]=value;
        else if (cmd=="probe" && (a=="--port"||a=="--asset"||a=="--calibration"||a=="--reference"||a=="--max-ticks"))
            o.paths[a.substr(2)]=value;
        else if (cmd=="gate" && (a=="--profile"||a=="--pin"||a=="--max-mm"||a=="--max-deg"||a=="--max-age-hours"))
            o.paths[a.substr(2)]=value;
        else if (a=="--port" && (project||file)) o.port=value;
        else if (a=="--fault" && cmd=="demo") o.fault=value;
        else if (a=="--max-step" && (project || cmd=="scan")) {
            J limit=parse(value);
            need(limit.is_number() && limit>=0,"--max-step requires a nonnegative number");
            o.max_step=limit.get<double>();
        }
        else if (a=="--require" && (project||cmd=="gate")) o.required=value;
        else if (((a=="--model"||a=="--weights") && (project||verify||cmd=="model")) ||
                 ((a=="--rig"||a=="--calibration") && (project||verify)) ||
                 (a=="--baseline" && (project||cmd=="check"||cmd=="lock")) ||
                 (a=="--dataset" && project)) o.paths[a.substr(2)]=value;
        else throw std::runtime_error("Unknown option "+a);
    }
    need(cmd=="probe" || cmd=="studio" || project || cmd=="snapshot" || cmd=="doctor" || cmd=="discover" || cmd=="demo" || positional,"Missing file or directory");
    if (cmd=="diff") need(o.paths.size()==2,"Expected two calibration files");
    need(o.port.empty()||o.live,"--port requires --live");
    need(!o.live || (!o.ci && env("GITHUB_ACTIONS","").empty()),"Live checks are local only");
    need(!o.ci || o.paths.empty(),"--ci requires unambiguous automatic discovery");
    if (verify || cmd=="model") need(o.paths.count("model"),"Supply --model");
    if (verify) need(o.paths.count("rig") && o.paths.count("calibration"),"Supply --rig and --calibration");
    if (cmd=="lock" || cmd=="check") need(o.paths.count("baseline"),"Supply --baseline");
    return o;
}
void discover(Options &o,Report &r) {
    std::map<string,std::vector<string>> paths;
    const std::map<string,string> keys{{"config.json","model"},{"rig.json","rig"},
                                      {"calibration.json","calibration"},{"robot.lock.json","baseline"}};
    const std::set<string> skip{"node_modules","build","dist","venv","__pycache__","videos","wandb","site-packages"};
    for (auto it=fs::recursive_directory_iterator(o.root);it!=fs::recursive_directory_iterator();++it) {
        auto path=it->path();
        string name=path.filename();
        if (it->is_directory() && (skip.count(name)||name.front()=='.')) it.disable_recursion_pending();
        if (!it->is_regular_file()) continue;
        if (name=="info.json" && path.parent_path().filename()=="meta")
            paths["dataset"].push_back(path.parent_path().parent_path());
        if (keys.count(name)) paths[keys.at(name)].push_back(path);
    }
    if (o.command=="doctor") {
        for (string k:{"dataset","model","rig","calibration","baseline"}) {
            auto &list=paths[k];
            std::sort(list.begin(),list.end());
            r.data["candidates"][k]=list;
            if (list.size()>1) r.fail("discovery.ambiguous","Select --"+k+" PATH for analyze");
        }
        if (paths["dataset"].empty()) r.fail("discovery.missing","No meta/info.json found");
        r.data["mode"]="inventory";
        r.checked("project_inventory");
        return;
    }
    if (o.live && paths["calibration"].empty()) paths["calibration"]=calibrations();
    for (auto &[k,v] : paths) if (!v.empty() && !o.paths.count(k)) {
        need(v.size()==1,"Multiple candidates. Supply --"+k+" PATH");
        o.paths[k]=v.front();
    }
}
void workflow(const string &root,Report &r) {
    string checks;
    for (const auto &c : r.data["checks"]) checks+=(checks.empty()?"":",")+c.get<string>();
    fs::path dir=fs::path(root)/".github"/"workflows";
    need(!fs::is_symlink(dir.parent_path()) && !fs::is_symlink(dir),"Refusing workflow directory symlink");
    fs::create_directories(dir);
    auto dest=dir/"rigboop.yml";
    string text=R"(name: Rigboop
on: [push, pull_request, workflow_dispatch]
permissions:
  contents: read
jobs:
  preflight:
    runs-on: ubuntu-latest
    timeout-minutes: 15
    steps:
      - uses: actions/checkout@v6
        with:
          persist-credentials: false
          lfs: true
      - uses: priiyanshuraj/rigboop@v)"+string(version)+"\n        with:\n          require: '"+checks+"'\n";
    if (r.data.contains("max_step"))
        text+="          max-step: '"+r.data.at("max_step").dump()+"'\n";
    if (fs::exists(dest)) {
        need(!fs::is_symlink(dest) && fs::is_regular_file(dest) && fs::file_size(dest)==text.size(),
             "Refusing to replace existing workflow");
        std::ifstream old(dest);
        need(string(std::istreambuf_iterator<char>(old),{})==text,"Workflow differs. Review manually.");
    } else create_new(dest,text);
    r.data["workflow"]=dest.string();
}
void run(Options o,Report &r) {
    if(o.command=="monitor"){
        Feedback f(read_json(o.root),r);
        if(o.paths.count("input")){
            need(!o.paths.count("timeout-ms"),"--timeout-ms only applies to stdin");
            auto path=fs::path(o.paths.at("input"));
            Gate file(path.parent_path(),r);
            auto data=file.read(path.filename().string());
            Hash h;h.add(data.data(),data.size());r.data["feedback"]["input_sha256"]=h.finish();
            f.bytes(data);
        }else{
            int timeout=o.paths.count("timeout-ms")?integer(parse(o.paths.at("timeout-ms")),1,600000,"timeout-ms"):5000;
            f.stream(timeout);
        }
        return;
    }
    if (o.command=="probe"){
        auto &p=o.paths;
        need(p.count("reference")==p.count("max-ticks"),"Pair --reference with --max-ticks");
        int ticks=p.count("max-ticks")?integer(parse(p.at("max-ticks")),0,4095,"--max-ticks"):0;
        return probe(p["port"],p["asset"],p["calibration"],p["reference"],ticks,o.test_pty,r);
    }
    if (o.command=="studio") {
        create_new("rigboop-studio.html",string(rb_studio_begin,rb_studio_end));
        r.data["studio"]="rigboop-studio.html";
        r.checked("offline_studio");return;
    }
    if (o.command=="example-cell") return example_cell(o.root,r);
    if (o.command=="gate") {
        Gate g(o.root,r);g.policy(o.required);g.profile=o.paths["profile"];
        for(auto [key,limit]:std::map<string,double*>{{"max-mm",&g.mm},{"max-deg",&g.deg},{"max-age-hours",&g.hours}})
            if(o.paths.count(key)){
                *limit=Gate::number(o.paths.at(key));
                need(*limit>=0,"Policy thresholds must be nonnegative");
            }
        g.run(o.paths["pin"]);return;
    }
    if (o.command=="diff")
        return diff_calibration(read_json(o.paths.at("before")),read_json(o.paths.at("after")),r);
    if (o.command=="init") return demo("",r,o.root);
    if (o.command=="doctor") return discover(o,r);
    if (o.command=="demo") return demo(o.fault,r);
    if (o.command=="discover") {
        r.data["adapters"]=adapters(); r.data["calibrations"]=calibrations();
        r.checked("passive_inventory");return;
    }
    const bool project=o.command=="analyze";
    const bool snapshot=o.command=="snapshot";
    if (project || snapshot) discover(o,r);
    auto &p=o.paths;
    if (snapshot) {
        need(!p.count("baseline"),"An existing baseline was found. Use analyze to check it.");
        need(p.count("rig") && p.count("calibration") && p.count("model") && p.count("dataset"),
             "A snapshot needs a dataset, model config, rig and calibration");
        p["baseline"]=(fs::path(o.root)/"robot.lock.json").string();
    }
    bool has_data=p.count("dataset");
    need(has_data || o.command=="calibration" || o.live,"No recording. Supply --dataset or try rigboop demo");
    need(!p.count("model") || has_data,"A model needs a dataset");
    need(!p.count("weights") || p.count("model"),"Weights require a model");
    need(!p.count("rig") || (p.count("model") && p.count("calibration")),"A rig needs model and calibration");
    need(!p.count("baseline") || p.count("rig"),"A baseline needs rig, calibration, model and recording");
    need(has_data || o.max_step<0,"--max-step requires a dataset");
    Recording rec;
    rec.max_step=o.max_step;
    J config,rig,cal;
    if (has_data) rec.scan(p.at("dataset"),r);
    if (p.count("model")) {
        fs::path file=p.at("model");
        if (fs::is_directory(file)) file/="config.json";
        config=read_json(file);
        policy(config,rec,r);
        auto tensors=file.parent_path()/"model.safetensors";
        if ((project || snapshot) && !p.count("weights") && fs::is_regular_file(tensors)) p["weights"]=tensors;
        if (p.count("weights")) weights(p.at("weights"),config,r);
    }
    if (p.count("calibration")) {
        cal=read_json(p.at("calibration"));
        if (p.count("rig")) {
            rig=read_json(p.at("rig"));
            hardware(rig,cal,rec,r);
            if (r.ok() && (rig.at("robot_type")=="so101_follower" || rig.at("robot_type")=="so_follower"))
                validate_calibration(cal);
        } else {validate_calibration(cal); r.checked("calibration_file");}
    }
    if (p.count("baseline")) {
        auto current=baseline(rec,config,rig,cal,p["weights"]);
        if (o.command=="lock" || snapshot) {
            if (r.ok()) {
                create_new(p.at("baseline"),current.dump(2)+"\n");
                r.data["baseline_path"]=p.at("baseline");
                r.checked("baseline_created");
            }
        } else {compare_lock(read_json(p.at("baseline")),current,r);r.checked("baseline_compared");}
    }
    if (o.live) {
        need(!cal.is_null(),"Specify --calibration FILE");
        auto cal_dir=fs::canonical(p.at("calibration")).parent_path();
        need(!fs::exists(cal_dir/".rigboop-sample") && (rig.is_null() || rig.at("robot_id")!="virtual"),
             "Synthetic sample detected. Live mode needs a real follower calibration.");
        if (has_data) {
            auto type=rec.info.at("robot_type");
            need(type=="so101_follower" || type=="so_follower","Live checks require SO-101");
            J order=J::array();
            for (string name:joints) order.push_back(name+".pos");
            for (auto k : {state,action}) r.match("serial.order",k,order,rec.names.at(k));
        }
        if (r.ok()) {
            if (o.port.empty()) {
                auto ports=adapters();
                need(ports.size()==1,"Specify --port DEVICE for the dedicated follower adapter");
                o.port=ports[0];
            }
            inspect(o.port,cal,r);
        }
    } else r.data["mode"]="offline";
    std::istringstream stream(o.required);
    string key;
    const auto &checks=r.data["checks"];
    while (std::getline(stream,key,',')) if (std::find(checks.begin(),checks.end(),key)==checks.end())
        r.fail("required","Missing required check "+key);
    if (o.ci && r.ok()) workflow(o.root,r);
}
void render(const J &data) {
    std::cout<<data.at("status").get<string>()<<" | ";
    for (auto &k : data.at("checks")) std::cout<<k.get<string>()<<" ";
    std::cout<<"\n";
    if (data.contains("dataset")) {
        auto &d=data.at("dataset");
        std::cout<<d.at("frames")<<" frames | "<<d.at("episodes")<<" episodes | "<<d.at("fps")<<" fps\n";
        size_t i=0;
        for (auto &bounds : d.at("ranges").at(action)) {
            const auto &names=d.at("names").at(action);
            std::cout<<"  "<<(names.is_array()?names.at(i).get<string>():to_string(i))<<" ";
            if (bounds.at(0).is_null()) std::cout<<"unavailable";
            else std::cout<<bounds.at(0).get<double>()<<" .. "<<bounds.at(1).get<double>();
            const auto &peak=d.at("peak_action_steps").at(i);
            if (!peak.is_null())
                std::cout<<" | peak step "<<peak.at("step")<<" at episode "<<peak.at("episode")
                         <<", frame "<<peak.at("frame");
            std::cout<<"\n";
            ++i;
        }
    }
    if (data.contains("candidates")) {
        for (auto &[kind,files]:data.at("candidates").items())
            std::cout<<"  "<<kind<<" "<<files.dump()<<"\n";
    }
    for (auto key : {"baseline_path","sample","adapters","calibrations","workflow","studio","example_pin"})
        if (data.contains(key)) std::cout<<key<<" "<<data.at(key)<<"\n";
    if (data.contains("changes")) {
        for (const auto &c:data.at("changes")) {
            int delta=c.at("delta");
            std::cout<<"  "<<c.at("joint").get<string>()<<"."<<c.at("field").get<string>()<<"  "
                     <<c.at("before")<<" -> "<<c.at("after")<<" ("<<(delta>0?"+":"")<<delta<<")\n";
        }
    }
    for (auto &[code,entry] : data.at("issues").items()) {
        if (data.contains("changes") && code.rfind("calibration.",0)==0) continue;
        std::cout<<code<<" ("<<entry.at("count")<<")\n";
        for (auto &e : entry.at("examples")) std::cout<<"  "<<e.get<string>()<<"\n";
        std::cout<<"  Next: "<<entry.at("hint").get<string>()<<"\n";
    }
    if(data.contains("feedback")&&data.at("feedback").contains("samples")){
        const auto &f=data.at("feedback");
        std::cout<<f.at("asset")<<" | "<<f.at("samples")<<" samples | max gap "<<f.at("max_gap_ms")<<" ms\n";
        for(auto &[joint,d]:f.at("joints").items())
            std::cout<<"  "<<joint<<"  "<<d.at("min")<<" .. "<<d.at("max")<<" "<<d.at("unit").get<string>()
                     <<" | peak "<<d.at("peak_speed")<<"/s\n";
    }
    if (data.contains("probe")&&data.contains("bus")) {
        for(auto &[name,m]:data.at("bus").at("motors").items())
            std::cout<<"  "<<name<<"  position "<<m.at("position_ticks")<<" ticks | voltage "
                     <<m.at("voltage_raw")<<" raw | temperature "<<m.at("temperature_raw")
                     <<" raw | torque "<<m.at("torque")<<" | moving "<<m.at("moving")<<"\n";
    }
    if (data.contains("bus")) {
        auto &bus=data.at("bus");
        std::cout<<bus.at("source").get<string>()<<" | "<<bus.at("motors").size()<<"/6 STS3215 motors read\n";
    }
}
} // namespace rb
int main(int argc,char **argv) {
    using namespace rb;
    if (argc==1 || string(argv[1])=="--help" || (argc>2 && string(argv[2])=="--help")) {
        std::cout<<help;return 0;
    }
    if (argc==2 && string(argv[1])=="--version") {std::cout<<version<<"\n";return 0;}
    if (argc==2 && string(argv[1])=="--engine") {std::cout<<"C++17 standalone | DuckDB "<<duckdb_library_version()<<"\n";return 0;}
    Report report;
    const auto end=std::find(argv+1,argv+argc,string("--"));
    bool json=std::find(argv+1,end,string("--json"))!=end;
    bool markdown=std::find(argv+1,end,string("--markdown"))!=end;
    int code=0;
    try {
        need(!(json && markdown),"Choose --json or --markdown");
        run(arguments(argc,argv),report);
        code=report.ok()?0:1;
    }
    catch (const std::exception &e) {report.fail("input",e.what());code=2;}
    report.data["exit_code"]=code;
    report.data["status"]=code==0?"PASS":code==1?"FAIL":"ERROR";
    for (auto &[key,issue]:report.data["issues"].items()) issue["hint"]=hint(key);
    if (json) std::cout<<report.data.dump(2,' ',false,J::error_handler_t::replace)<<"\n";
    else if (markdown) summary(report.data);
    else render(report.data);
    return code;
}
