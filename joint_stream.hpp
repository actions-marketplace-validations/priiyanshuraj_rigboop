#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace rb {
// ROS-independent conversion. Epoch timestamps stay integer until the
// difference is computed to preserve sub-millisecond spacing.
class JointStream {
    std::vector<std::string> order;
    int64_t first=-1, last=-1;
public:
    void receive(int64_t seconds,uint32_t nanos,const std::vector<std::string> &names,
                 const std::vector<double> &positions,std::ostream &out){
        if(seconds<0||seconds>INT32_MAX||nanos>=1000000000)throw std::runtime_error("Invalid ROS timestamp");
        const int64_t stamp=seconds*1000000000LL+nanos;
        if(stamp<=last)throw std::runtime_error("Timestamp did not advance");
        if(names.empty()||names.size()>1024||names.size()!=positions.size())
            throw std::runtime_error("Expected one named position per joint");
        std::map<std::string,double> row;
        for(size_t i=0;i<names.size();++i){
            const auto &n=names[i];
            if(n.empty()||n=="time_s"||n.size()>180||n.find_first_of(",\n\r\"")!=std::string::npos||
               !std::isfinite(positions[i])||!row.emplace(n,positions[i]).second)
                throw std::runtime_error("Invalid joint name or position");
        }
        if(first<0){
            first=stamp;order=names;
            out<<"time_s";for(auto &n:order)out<<','<<n;
            out<<'\n';
        }
        if(row.size()!=order.size()||!std::all_of(order.begin(),order.end(),[&](auto &n){return row.count(n);}))
            throw std::runtime_error("Joint set changed during capture");
        out<<std::setprecision(17)<<double(stamp-first)/1e9;
        for(auto &n:order)out<<','<<row.at(n);
        out<<std::endl;
        if(!out)throw std::runtime_error("Failed to stream positions");
        last=stamp;
    }
};
} // namespace rb
