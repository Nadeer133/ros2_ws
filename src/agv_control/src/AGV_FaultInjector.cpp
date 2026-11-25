#include "rclcpp/rclcpp.hpp"
#include "sensor_msgs/msg/laser_scan.hpp"
#include "my_ros2_interfaces/msg/agv_fault_injection.hpp"

using namespace std;

class FaultInjector : public rclcpp::Node
{
public:
    FaultInjector() : Node("fault_injector"),lidarfaultcmd_(0)
    {
        faultcmdsub_=this->create_subscription<my_ros2_interfaces::msg::AgvFaultInjection>("agv_fault_command",10,std::bind(&FaultInjector::faultcmdCallBack,this,placeholders::_1));
        lidarsub_=this->create_subscription<sensor_msgs::msg::LaserScan>("/scan_raw",10,std::bind(&FaultInjector::faultinjCallBack,this,placeholders::_1));
        scanprimpub_=this->create_publisher<sensor_msgs::msg::LaserScan>("/scan_prim",10);
        scansecpub_=this->create_publisher<sensor_msgs::msg::LaserScan>("/scan_sec",10);
        RCLCPP_INFO(this->get_logger(),"Fault Injection Node Active!");
    }
private:
    void faultcmdCallBack(const my_ros2_interfaces::msg::AgvFaultInjection::SharedPtr faultcmd_){
        lidarfaultcmd_=faultcmd_->data;
    }
    void faultinjCallBack(const sensor_msgs::msg::LaserScan::SharedPtr scanrawdata_){
        scandata_= *scanrawdata_;
        if(lidarfaultcmd_==0){
            scanprimpub_->publish(scandata_);
            scansecpub_->publish(scandata_);
        }
        else if(lidarfaultcmd_==1)
        {
            scansecpub_->publish(scandata_); //Lidar Prim channel fault
        }
        else{
            //Lidar Dual channel fault 
            return;
        }

    }


uint8_t lidarfaultcmd_;
rclcpp::TimerBase::SharedPtr timer_;
sensor_msgs::msg::LaserScan scandata_;
rclcpp::Subscription<sensor_msgs::msg::LaserScan>::SharedPtr lidarsub_;
rclcpp::Subscription<my_ros2_interfaces::msg::AgvFaultInjection>::SharedPtr faultcmdsub_;
rclcpp::Publisher<sensor_msgs::msg::LaserScan>::SharedPtr scanprimpub_;
rclcpp::Publisher<sensor_msgs::msg::LaserScan>::SharedPtr scansecpub_;
};

int main(int argc, char **argv)
{
    rclcpp::init(argc, argv);
    auto node = std::make_shared<FaultInjector>();
    rclcpp::spin(node);
    rclcpp::shutdown();
    return 0;
}