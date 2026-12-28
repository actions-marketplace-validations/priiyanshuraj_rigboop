#include "joint_stream.hpp"
#include <cassert>
#include <sstream>
#include <iostream>
int main(){
    rb::JointStream stream;
    std::ostringstream data;
    stream.receive(1700000000,950000000,{"turn","lift"},{0.02,0.10},data);
    stream.receive(1700000001,0,{"lift","turn"},{0.105,0.045},data);
    stream.receive(1700000001,50000000,{"turn","lift"},{0.07,0.11},data);
    assert(data.str().find("time_s,turn,lift\n0,")==0);
    auto reject=[&](auto operation){
        try{operation();}catch(const std::runtime_error &){return;}
        throw std::runtime_error("Invalid observation accepted");
    };
    reject([&]{stream.receive(1700000001,0,{"turn","lift"},{1,0},data);});
    reject([&]{stream.receive(1700000002,0,{"turn","turn"},{1,0},data);});
    reject([&]{stream.receive(1700000002,0,{"turn","lift"},{1,NAN},data);});
    reject([&]{stream.receive(1700000002,0,{"turn","extra"},{1,0},data);});
    std::cout<<data.str();
}
