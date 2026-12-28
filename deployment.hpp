#pragma once
#include "recording.hpp"
#include "serial.hpp"
#include <openssl/evp.h>

namespace rb {
struct Hash {
    EVP_MD_CTX *ctx=EVP_MD_CTX_new();
    Hash() { need(ctx && EVP_DigestInit_ex(ctx,EVP_sha256(),nullptr)==1,"SHA-256 unavailable"); }
    ~Hash() { EVP_MD_CTX_free(ctx); }
    void add(const char *s,size_t n) { need(EVP_DigestUpdate(ctx,s,n)==1,"Digest failed"); }
    void file(const fs::path &path) {
        std::ifstream f(path,std::ios::binary);
        need(bool(f),"Cannot read "+path.string());
        char buf[65536];
        while (f) { f.read(buf,sizeof(buf)); add(buf,size_t(f.gcount())); }
        need(f.eof(),"File read failed");
    }
    string finish() {
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned length=0;
        need(EVP_DigestFinal_ex(ctx,out,&length)==1,"Cannot finalize digest");
        string hex;
        for (unsigned i=0;i<length;++i) {
            hex+="0123456789abcdef"[out[i]>>4];
            hex+="0123456789abcdef"[out[i]&15];
        }
        return hex;
    }
};
inline string digest(const J &v) {
    Hash hash;
    auto raw=v.dump(-1,' ',true);
    hash.add(raw.data(),raw.size());
    return hash.finish();
}
inline void policy(const J &config,const Recording &rec,Report &r) {
    const auto &inputs=config.at("input_features"), &outputs=config.at("output_features");
    need(config.at("type").is_string() && inputs.contains(state) && !inputs.contains(action) &&
         outputs.size()==1 && outputs.contains(action),"Expected state input and one action output");
    for (auto *group : {&inputs,&outputs}) for (auto &[k,f] : group->items()) {
        const auto &shape=f.at("shape");
        need(shape.is_array() && !shape.empty(),"Invalid policy shape");
        for (const auto &dim : shape) integer(dim,1,INT_MAX,k);
        if (k==action || k==state) {
            const auto &expected=rec.info.at("features").at(k);
            r.match("model.type",k,k==action?"ACTION":"STATE",f.at("type"));
            r.match("model.shape",k,shape,expected.at("shape"));
            if (f.contains("names") && !f.at("names").is_null())
                r.match("model.order",k,f.at("names"),rec.names.at(k));
        } else if (f.at("type")=="VISUAL") {
            if (!rec.views.contains(k)) r.fail("model.camera_missing","Missing "+k);
            else {
                const auto &v=rec.views.at(k);
                r.match("model.camera_shape",k,shape,J::array({v[2],v[0],v[1]}));
            }
        } else r.fail("model.unsupported",k);
    }
    for (string k : {"fps","robot_type"}) if (config.contains(k))
        r.match(k=="fps"?"model.fps":"model.robot",k,config.at(k),rec.info.at(k));
    J keys=J::array();
    for (auto &[name,_] : inputs.items()) keys.push_back(name);
    r.data["policy"]={{"type",config.at("type")},{"inputs",keys}};
    r.checked("model_config");
}

inline void weights(const fs::path &path,const J &policy,Report &r) {
    need(policy.at("type")=="act","Checkpoint validation requires ACT");
    auto dim=integer(policy.at("dim_model"),1,INT_MAX,"dim_model");
    auto steps=integer(policy.at("chunk_size"),1,INT_MAX,"chunk_size");
    auto width=integer(policy.at("output_features").at("action").at("shape").at(0),1,65536,"action width");
    std::ifstream in(path,std::ios::binary);
    uint64_t n=0;
    need(bool(in.read(reinterpret_cast<char*>(&n),8)) && n>0 && n<=100000000,"Invalid tensor header");
    string header(n,' ');
    need(bool(in.read(header.data(),n)) && header[0]=='{',"Truncated tensor header");
    J table=parse(header);
    uint64_t payload=fs::file_size(path)-8-n;
    std::vector<std::pair<uint64_t,uint64_t>> segments;
    for (auto &[name,t] : table.items()) {
        if (name=="__metadata__") continue;
        const J &p=t.at("data_offsets");
        need(p.size()==2 && p.at(0).is_number_unsigned() && p.at(1).is_number_unsigned() &&
             p.at(0)<=p.at(1) && p.at(1)<=payload,"Bad tensor offsets: "+name);
        segments.emplace_back(p.at(0).get<uint64_t>(),p.at(1).get<uint64_t>());
    }
    std::sort(segments.begin(),segments.end());
    uint64_t end=0;
    for (auto [a,b] : segments) {need(a==end,"Gap or overlap in tensor file");end=b;}
    need(end==payload,"Unexpected tensor file size");
    J expected={{"action_head.weight",{width,dim}},{"action_head.bias",J::array({width})},
                {"decoder_pos_embed.weight",{steps,dim}}};
    for (auto &[suffix,shape] : expected.items()) {
        const J *entry=nullptr;
        int count=0;
        for (auto &[key,t] : table.items()) {
            if (key==suffix || (key.size()>suffix.size() &&
                key.compare(key.size()-suffix.size()-1,string::npos,"."+suffix)==0)) {entry=&t;++count;}
        }
        if (count!=1) {r.fail("weights.key",suffix);continue;}
        r.match("weights.shape",suffix,shape,entry->at("shape"));
        auto dtype=entry->at("dtype");
        uint64_t bytes=dtype=="F64"?8:dtype=="F32"?4:(dtype=="F16" || dtype=="BF16")?2:0;
        for (auto &d : shape) {
            auto factor=d.get<uint64_t>();
            need(bytes<=UINT64_MAX/factor,"Tensor dimensions overflow");
            bytes*=factor;
        }
        const auto &p=entry->at("data_offsets");
        if (!bytes || bytes!=p.at(1).get<uint64_t>()-p.at(0).get<uint64_t>())
            r.fail("weights.storage",suffix);
    }
    r.checked("act_tensor_headers");
}
inline void hardware(const J &rig,const J &cal,const Recording &rec,Report &r) {
    for (string key : {"robot_type","robot_id"})
        need(rig.at(key).is_string() && rig.at(key)!="","Invalid "+key);
    need(rig.at("use_degrees").is_boolean() && rig.at("fps").is_number() && rig.at("fps")>0,
         "Invalid units or rate");
    for (string k : {"robot_type","fps","use_degrees"})
        if (k!="use_degrees" || rec.info.contains(k)) r.match("rig."+k,k,rec.info.at(k),rig.at(k));
    const auto &motors=rig.at("joints");
    need(motors.is_array() && !motors.empty(),"Expected ordered joint list");
    J names=J::array();
    std::set<string> seen;
    std::set<int> ids;
    for (const auto &m : motors) {
        string name=m.at("name");
        int id=integer(m.at("id"),1,253,name);
        need(!name.empty() && seen.insert(name).second && ids.insert(id).second,"Repeated motor name or ID");
        names.push_back(name+".pos");
        if (!cal.contains(name)) {r.fail("rig.motors","Missing "+name);continue;}
        auto &saved=cal.at(name);
        for (auto k : {"id","drive_mode","homing_offset","range_min","range_max"})
            need(saved.at(k).is_number_integer(),name+" invalid "+k);
        r.match("rig.motor_id",name,id,saved.at("id"));
        if (saved.at("range_min")>=saved.at("range_max") ||
            (saved.at("drive_mode")!=0 && saved.at("drive_mode")!=1)) r.fail("rig.calibration",name);
        if (m.contains("action_range")) {
            auto &range=m.at("action_range");
            need(range.size()==2 && range.at(0).is_number() && range.at(1).is_number() &&
                 range.at(0)<range.at(1),"Invalid action range");
            auto &order=rec.names.at(action);
            auto it=std::find(order.begin(),order.end(),name+".pos");
            if (it!=order.end()) {
                auto &bounds=rec.ranges.at(action).at(it-order.begin());
                if (!bounds.at(0).is_null() && (bounds.at(0)<range.at(0) || bounds.at(1)>range.at(1)))
                    r.fail("rig.action_range",name);
            }
        }
    }
    for (auto &[name,_] : cal.items()) if (!seen.count(name)) r.fail("rig.motors","Extra "+name);
    for (string k : {state,action}) r.match("rig.order",k,rec.names.at(k),names);
    auto &cams=rig.at("cameras");
    need(cams.is_object(),"Expected camera mapping");
    seen.clear();
    for (auto &[key,cam] : cams.items()) {
        string id=cam.at("id");
        need(!id.empty() && cam.at("shape").size()==3,"Invalid camera "+key);
        for (auto &v : cam.at("shape")) integer(v,1,INT_MAX,key);
        if (!seen.insert(id).second) r.fail("rig.camera_id",key);
    }
    for (auto &[key,shape] : rec.views.items()) {
        if (!cams.contains(key)) r.fail("rig.camera_missing",key);
        else r.match("rig.camera_shape",key,shape,cams.at(key).at("shape"));
    }
    r.data["hardware"]={{"robot_type",rig.at("robot_type")},{"motors",ids.size()},
                         {"cameras",cams.size()},{"use_degrees",rig.at("use_degrees")}};
    r.checked("hardware_files");
}
inline J baseline(const Recording &rec,const J &config,const J &rig,const J &cal,const string &weights_path) {
    Hash parts;
    for (auto &path : rec.shards) parts.file(path);
    J checkpoint=nullptr, motors=J::object();
    if (!weights_path.empty()) {Hash w;w.file(weights_path);checkpoint=w.finish();}
    for (auto &[k,v] : cal.items()) motors[k]=digest(v);
    return {{"format",1},{"dataset",{{"info",digest(rec.info)},{"parquet",parts.finish()}}},
            {"policy_config",digest(config)},{"checkpoint",checkpoint},{"rig",rig},{"calibration",motors}};
}
inline void compare_lock(const J &a,const J &b,Report &r,string path="lock") {
    if (a.is_object() && b.is_object()) {
        for (auto &[k,v] : a.items()) {
            if (b.contains(k)) compare_lock(v,b.at(k),r,path+"."+k);
            else r.fail("drift",path+"."+k+" removed");
        }
        for (auto &[k,v] : b.items()) if (!a.contains(k)) r.fail("drift",path+"."+k+" added");
    } else if (a!=b) r.fail("drift",path+" changed");
}
// Compare only validated SO-101 files. A calibration diff is never a write to a servo.
inline void diff_calibration(const J &before,const J &after,Report &r) {
    validate_calibration(before);
    validate_calibration(after);
    r.data["mode"]="offline";
    auto &changes=r.data["changes"];
    changes=J::array();
    for (string joint : joints) {
        for (string field : {"drive_mode","homing_offset","range_min","range_max"}) {
            const int a=before.at(joint).at(field),b=after.at(joint).at(field);
            if (a==b) continue;
            changes.push_back({{"joint",joint},{"field",field},{"before",a},{"after",b},{"delta",b-a}});
            r.fail("calibration."+field,joint+" "+to_string(a)+" -> "+to_string(b));
        }
    }
    r.checked("calibration_diff");
}
} // namespace rb
