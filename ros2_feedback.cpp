// Optional C++17 subscriber. Only ROS workstations need this build target.
#include "joint_stream.hpp"
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/joint_state.hpp>
#include <chrono>
#include <iostream>
#include <charconv>

int main(int argc,char **argv){
    using namespace std::chrono;
    using State = sensor_msgs::msg::JointState;
    int result=0;
    try {
        if(argc>3)throw std::runtime_error("Usage: rigboop-ros2 [TOPIC] [SAMPLES]");
        std::string topic=argc>1?argv[1]:"/joint_states";
        int remaining=100;
        if(argc==3){
            std::string input=argv[2];
            auto n=std::from_chars(input.data(),input.data()+input.size(),remaining);
            if(n.ec!=std::errc()||n.ptr!=input.data()+input.size()||remaining<2||remaining>1000000)
                throw std::runtime_error("Expected 2 to 1000000 samples");
        }
        rclcpp::init(0,nullptr);
        auto options=rclcpp::NodeOptions().enable_rosout(false).start_parameter_services(false);
        auto node=std::make_shared<rclcpp::Node>("rigboop_readback",options);
        rb::JointStream stream;
        auto last=steady_clock::now();
        auto sub=node->create_subscription<State>(topic,rclcpp::SensorDataQoS(),
            [&](State::ConstSharedPtr msg){
                if(!remaining)return;
                auto &time=msg->header.stamp;
                stream.receive(time.sec,time.nanosec,msg->name,msg->position,std::cout);
                --remaining;last=steady_clock::now();
            });
        rclcpp::executors::SingleThreadedExecutor executor;
        executor.add_node(node);
        while(rclcpp::ok()&&remaining){
            executor.spin_once(milliseconds(100));
            if(steady_clock::now()-last>seconds(5))throw std::runtime_error("JointState timeout");
        }
        if(remaining)throw std::runtime_error("Capture interrupted");
    }catch(const std::exception &e){
        std::cerr<<e.what()<<'\n';result=2;
    }
    if(rclcpp::ok())rclcpp::shutdown();
    return result;
}
