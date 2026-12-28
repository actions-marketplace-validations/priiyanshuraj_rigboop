#pragma once
#include "native.hpp"
#include <atomic>
#include <chrono>
#include <thread>
#include <sys/file.h>
#include <poll.h>
#include <pty.h>
#include <termios.h>

namespace rb {
constexpr std::array<const char*,6> joints = {
    "shoulder_pan","shoulder_lift","elbow_flex","wrist_flex","wrist_roll","gripper"};
inline void validate_calibration(const J &cal) {
    need(cal.is_object() && cal.size() == 6, "Expected six SO-101 motors");
    int id = 0;
    for (string name : joints) {
        ++id;
        const auto &m = cal.at(name);
        integer(m.at("id"),id,id,name + ".id");
        integer(m.at("drive_mode"),0,1,name + ".drive_mode");
        integer(m.at("homing_offset"),-2047,2047,name + ".homing_offset");
        int lo = integer(m.at("range_min"),0,4094,name + ".range_min");
        integer(m.at("range_max"),lo+1,4095,name + ".range_max");
    }
}

inline std::vector<string> adapters(const fs::path &root = "/sys/class/tty") {
    const std::set<string> ids{"1a86:7523","1a86:55d3","1a86:55d4","10c4:ea60","0403:6001"};
    std::vector<string> found;
    if (!fs::is_directory(root)) return found;
    for (const auto &entry : fs::directory_iterator(root)) {
        string name = entry.path().filename();
        if (name.rfind("ttyUSB",0) && name.rfind("ttyACM",0)) continue;
        std::error_code err;
        auto dir = fs::canonical(entry.path()/"device",err);
        if (err) continue;
        for (int n = 0; n < 6 && dir.has_parent_path(); ++n,dir=dir.parent_path()) {
            string vendor,product;
            if (std::ifstream(dir/"idVendor") >> vendor && std::ifstream(dir/"idProduct") >> product) {
                if (ids.count(vendor+":"+product)) found.push_back("/dev/"+name);
                break;
            }
        }
    }
    std::sort(found.begin(),found.end());
    return found;
}
inline string env(const char *key, const string &fallback) {
    const char *v = std::getenv(key);
    return v && *v ? v : fallback;
}
inline std::vector<string> calibrations() {
    string hf = env("HF_HOME",env("XDG_CACHE_HOME",env("HOME","")+"/.cache")+"/huggingface");
    fs::path home = env("HF_LEROBOT_CALIBRATION",env("HF_LEROBOT_HOME",hf+"/lerobot")+"/calibration");
    std::vector<string> list;
    for (auto type : {"so101_follower","so_follower"}) {
        auto dir = home/"robots"/type;
        if (fs::is_directory(dir))
            for (const auto &e : fs::directory_iterator(dir))
                if (e.is_regular_file() && e.path().extension()==".json") list.push_back(e.path());
    }
    std::sort(list.begin(),list.end());
    return list;
}
using Byte = uint8_t;
using Bytes = std::vector<Byte>;
inline Byte checksum(const Bytes &buf) {
    unsigned sum = 0;
    for (size_t i=2;i<buf.size();++i) sum += buf[i];
    return Byte(~sum);
}

// Serial writes are limited to individually addressed READ requests.
inline Bytes request(int id,int address,int size) {
    need(id>=1 && id<=6 && ((address==3 && size==2) || (address==9 && size==4) ||
                           (address==31 && size==2) || (address==9 && size==7) ||
                           (address==31 && size==3) || (address==40 && size==1) ||
                           (address==56 && size==8) || (address==66 && size==1)), "Unsupported register read");
    Bytes cmd{255,255,Byte(id),4,2,Byte(address),Byte(size)};
    cmd.push_back(checksum(cmd));
    return cmd;
}

inline void transfer(int fd,Bytes &b,bool sending) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + milliseconds(350);
    size_t n = 0;
    while (n < b.size()) {
        auto left = duration_cast<milliseconds>(deadline - steady_clock::now()).count();
        need(left>0,"Serial timeout or incomplete response");
        pollfd ready{fd,short(sending ? POLLOUT : POLLIN),0};
        int result = poll(&ready,1,int(left));
        if (result<0 && errno==EINTR) continue;
        syscheck(result>=0,"Serial poll");
        need(result && (ready.revents & ready.events),"Serial timeout or disconnected device");
        auto chunk = sending ? ::write(fd,b.data()+n,b.size()-n) : ::read(fd,b.data()+n,b.size()-n);
        if (chunk<0 && (errno==EINTR || errno==EAGAIN)) continue;
        syscheck(chunk>0,"Serial transfer");
        n+=size_t(chunk);
    }
}
class Port {
    Fd dev;
    termios saved{};
public:
    explicit Port(const string &path) : dev(::open(path.c_str(),O_RDWR|O_CLOEXEC|O_NOCTTY|O_NONBLOCK)) {
        syscheck(dev.fd>=0,"Open "+path);
        syscheck(::isatty(dev.fd)==1,"Expected a serial terminal");
        syscheck(flock(dev.fd,LOCK_EX|LOCK_NB)==0,"Port busy");
        syscheck(tcgetattr(dev.fd,&saved)==0,"Read serial settings");
        termios settings=saved;
        cfmakeraw(&settings);
        settings.c_cflag &= ~(PARENB|CSTOPB|CSIZE|CRTSCTS|HUPCL);
        settings.c_cflag |= CS8|CLOCAL|CREAD;
        syscheck(cfsetspeed(&settings,B1000000)==0,"Set 1 Mbps");
        syscheck(tcsetattr(dev.fd,TCSAFLUSH,&settings)==0,"Apply serial settings");
    }
    ~Port() { tcsetattr(dev.fd,TCSANOW,&saved); }
    Bytes read_block(int id,int address,int n) {
        auto cmd=request(id,address,n);
        Bytes reply(n+6);
        try {
            transfer(dev.fd,cmd,true);
            transfer(dev.fd,reply,false);
        } catch (const std::exception &e) {
            throw std::runtime_error("ID "+to_string(id)+" register "+to_string(address)+": "+e.what());
        }
        need(reply[0]==255 && reply[1]==255 && reply[2]==id && reply[3]==n+2 && checksum(reply)==0,
             "Invalid reply header or checksum on ID "+to_string(id));
        need(reply[4]==0,"Servo status "+to_string(reply[4])+" on ID "+to_string(id));
        return Bytes(reply.begin()+5,reply.end()-1);
    }
};
inline int word(const Bytes &b, size_t offset=0) { return b.at(offset)+256*b.at(offset+1); }

inline void inspect(const string &device,const J &cal,Report &r,bool simulated=false) {
    validate_calibration(cal);
    need(simulated || env("GITHUB_ACTIONS","").empty(),"Live checks are disabled on GitHub Actions");
    auto &bus=r.data["bus"];
    bus={{"source",(simulated||fs::canonical(device).string().rfind("/dev/pts/",0)==0)?"virtual":"serial"},{"motors",J::object()}};
    Port port(device);
    int id=0;
    for (string name : joints) {
        int model=word(port.read_block(++id,3,2));
        if (model!=777) {
            r.match("serial.model",name,777,model);
            return;
        }
        auto limits=port.read_block(id,9,4);
        int raw=word(port.read_block(id,31,2));
        need(raw<=4095,"Invalid homing offset encoding on "+name);
        int offset=(raw&2048)?-(raw&2047):raw;
        J m={{"id",id},{"model",model},{"range_min",word(limits)},{"range_max",word(limits,2)},
             {"homing_offset",offset}};
        bus["motors"][name]=m;
        for (string field : {"range_min","range_max","homing_offset"})
            r.match("serial."+field,name,cal.at(name).at(field),m.at(field));
    }
    r.checked(simulated?"virtual_calibration":"live_calibration");
}
} // namespace rb
