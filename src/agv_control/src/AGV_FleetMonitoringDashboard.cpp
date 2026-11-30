#include "rclcpp/rclcpp.hpp"
#include "my_ros2_interfaces/msg/agv_health_state.hpp"
#include "my_ros2_interfaces/msg/agv_actv_lidar_channel.hpp"
#include "my_ros2_interfaces/msg/agv_fault_injection.hpp"
#include "action_msgs/msg/goal_status_array.hpp"
#include "nav_msgs/msg/odometry.hpp"
#include "geometry_msgs/msg/pose_stamped.hpp"
#include "nav2_msgs/action/navigate_to_pose.hpp"
#include "geometry_msgs/msg/pose_with_covariance_stamped.hpp"
#include "sensor_msgs/msg/joint_state.hpp"
#include <mqtt/async_client.h>
#include <nlohmann/json.hpp>

using namespace std;
using namespace std::chrono_literals;

class FleetMonitoringDashboard : public rclcpp::Node
{
public:
    FleetMonitoringDashboard() : Node("fleet_monitor"),client_("tcp://localhost:1883","agv_001")
    {
        healthstsub_=this->create_subscription<my_ros2_interfaces::msg::AgvHealthState>("/agv_healthstate",1,std::bind(&FleetMonitoringDashboard::healthstateCallBack,this,std::placeholders::_1));
        actvchnlsub_=this->create_subscription<my_ros2_interfaces::msg::AgvActvLidarChannel>("/agv_actvlidarchnl",1,std::bind(&FleetMonitoringDashboard::ActvLidarChannelCallBack,this,std::placeholders::_1));
        navgoalstsub_=this->create_subscription<action_msgs::msg::GoalStatusArray>("/navigate_to_pose/_action/status",1,std::bind(&FleetMonitoringDashboard::navgoalstCallBack,this,std::placeholders::_1));
        navodomsub_=this->create_subscription<nav_msgs::msg::Odometry>("/ackermann_steering_controller/odometry",1,std::bind(&FleetMonitoringDashboard::navodomCallBack,this,std::placeholders::_1));
        currdestsub_=this->create_subscription<geometry_msgs::msg::PoseStamped>("/goal_pose",1,std::bind(&FleetMonitoringDashboard::currdestCallBack,this,std::placeholders::_1));
        feedbacksub_=this->create_subscription<nav2_msgs::action::NavigateToPose_FeedbackMessage>("/navigate_to_pose/_action/feedback",1,std::bind(&FleetMonitoringDashboard::feedbackCallBack,this,std::placeholders::_1));
        currpossub_=this->create_subscription<geometry_msgs::msg::PoseWithCovarianceStamped>("/amcl_pose",1,std::bind(&FleetMonitoringDashboard::currposeCallBack,this,std::placeholders::_1));
        steeragsub_=this->create_subscription<sensor_msgs::msg::JointState>("/joint_states",1,std::bind(&FleetMonitoringDashboard::steeragCallBack,this,std::placeholders::_1));

        faultcmdpub_=this->create_publisher<my_ros2_interfaces::msg::AgvFaultInjection>(
            "/agv_fault_command",10);


        // NEW: Register the callback that will be executed
        // whenever an MQTT message is received.
        client_.set_message_callback(std::bind(&FleetMonitoringDashboard::mqttMessageCallback,this,std::placeholders::_1));


        // NEW: Subscribe to the fault command topic whenever
        // the MQTT connection is established or re-established.
        client_.set_connected_handler(
            [this](const std::string &)
            {
                client_.subscribe(
                    "fleet/agv_001/commands/fault",1);
            }
        );


        mqtt::connect_options conn_opts;
        conn_opts.set_automatic_reconnect(true); // for automatic re attempting of reconnection incase connection to broker is lost
        client_.connect(conn_opts);
        mqtt_timer_=this->create_wall_timer(500ms,std::bind(&FleetMonitoringDashboard::publishMQTTData,this));

    }

private:

    void healthstateCallBack(const my_ros2_interfaces::msg::AgvHealthState::SharedPtr healthstmsg_){
        healthstate_ = *healthstmsg_;
        healthst_ = healthstate_.msg; //overall health status: normal/failop/error
    }

    void ActvLidarChannelCallBack(const my_ros2_interfaces::msg::AgvActvLidarChannel::SharedPtr actvchnlmsg_){
        actvlidarchnl_=*actvchnlmsg_;
        if(actvlidarchnl_.chnl==0){
            primlidst_="FAULTY";
            seclidst_="FAULTY";
            channelID_="0:INVALID";
        }
        else if(actvlidarchnl_.chnl==1){
            primlidst_="HEALTHY";
            seclidst_="STANDBY";
            channelID_="1:PRIMARY";
        }
        else if(actvlidarchnl_.chnl==2){
            primlidst_="FAULTY";
            seclidst_="HEALTHY";
            channelID_="2:SECONDARY";
        }
    }

    void navgoalstCallBack(const action_msgs::msg::GoalStatusArray::SharedPtr navstatusmsg_){
        if(navstatusmsg_->status_list.empty()){
            return;
        }
        nav2goalst_=navstatusmsg_->status_list.back();
        if(nav2goalst_.status==2){
            navstate_="EXECUTING";
        }
        else if(nav2goalst_.status==4){
            navstate_="SUCCEEDED";
        }
        else if(nav2goalst_.status==6){
            navstate_="ABORTED";
        }

    }

    void navodomCallBack(const nav_msgs::msg::Odometry::SharedPtr navodommsg_){
        navodomst_=*navodommsg_;
        linvehvel_=navodomst_.twist.twist.linear.x;
        angvehvel_=navodomst_.twist.twist.angular.z;
        if(abs(linvehvel_)>0.1){
            vehstate_="MOVING";
        }
        else{
            vehstate_="IDLE";
        }

    }

    void currposeCallBack(const geometry_msgs::msg::PoseWithCovarianceStamped::SharedPtr currposemsg_){
        currpose_=*currposemsg_;
        xcor_=currpose_.pose.pose.position.x; //curr x cordinate
        ycor_=currpose_.pose.pose.position.y; //curr y cordinate
    }

    void currdestCallBack(const geometry_msgs::msg::PoseStamped::SharedPtr currdestmsg_){
        currdestn_=*currdestmsg_;
        dest_xcor_=currdestn_.pose.position.x;
        dest_ycor_=currdestn_.pose.position.y;
    }

    void feedbackCallBack(const nav2_msgs::action::NavigateToPose_FeedbackMessage::SharedPtr feedbackmsg_){
        feedback_=*feedbackmsg_;
        dist_rem_=feedback_.feedback.distance_remaining;
    }

    void steeragCallBack(
    const sensor_msgs::msg::JointState::SharedPtr steeragmsg_)
    {
        for (size_t i = 0; i < steeragmsg_->name.size(); i++)
        {
            if (i >= steeragmsg_->position.size())
                break;

            if (steeragmsg_->name[i] == "front_left_rack_steering_support_joint")
            {
                steerag_left_ = steeragmsg_->position[i];
            }
            else if (steeragmsg_->name[i] == "front_right_rack_steering_support_joint")
            {
                steerag_right_ = steeragmsg_->position[i];
            }
        }
    }


    // NEW: Callback for receiving fault commands from MQTT.
    void mqttMessageCallback(mqtt::const_message_ptr msg)
    {
        // Process messages only from the fault command topic.
        if(msg->get_topic() != "fleet/agv_001/commands/fault"){
            return;
        }

        // Ignore stored fault commands received after subscribing.
        if(msg->is_retained()){
            return;
        }

        // Extract the incoming MQTT payload as a string.
        std::string payload = msg->to_string();

        // Accept only the three supported fault commands.
        // 0 = Normal, 1 = Primary fault, 2 = Both channel faults.
        if(payload != "0" && payload != "1" && payload != "2"){
            RCLCPP_WARN(this->get_logger(),"Invalid fault command received");
            return;
        }

        // Convert the string payload into a ROS 2 UInt8 message.
        my_ros2_interfaces::msg::AgvFaultInjection faultmsg;
        faultmsg.data = static_cast<uint8_t>(std::stoi(payload));

        // Forward the command to the existing fault injector.
        faultcmdpub_->publish(faultmsg);

        RCLCPP_INFO(this->get_logger(),
                    "Fault command forwarded: %d",
                    static_cast<int>(faultmsg.data));
    }


    void publishMQTTData(){
        if (!client_.is_connected())
        {
            return;
        }
        nlohmann::json health_data_;
        health_data_["AGV_Health"]=healthst_;
        health_data_["AGV_Lidar_PrimChannel"]=primlidst_;
        health_data_["AGV_Lidar_SecChannel"]=seclidst_;
        health_data_["AGV_Active_LidarChannel"]=channelID_;

        std::string health_topic = "fleet/agv_001/health";
        std::string health_payload = health_data_.dump();
        auto health_msg = mqtt::make_message(health_topic,health_payload);
        health_msg->set_qos(1);
        health_msg->set_retained(true);
        client_.publish(health_msg);

        nlohmann::json navigation_data_;
        navigation_data_["AGV_Navigation_Status"]=navstate_;
        navigation_data_["AGV_Vehicle_Status"]=vehstate_;
        navigation_data_["AGV_Destination_Position_x"]=dest_xcor_;
        navigation_data_["AGV_Destination_Position_y"]=dest_ycor_;
        navigation_data_["AGV_Distance_Remaining"]=dist_rem_;

        std::string nav_topic = "fleet/agv_001/navigation";
        std::string nav_payload = navigation_data_.dump();
        auto navigation_msg = mqtt::make_message(nav_topic,nav_payload);
        navigation_msg->set_qos(1);
        navigation_msg->set_retained(true);
        client_.publish(navigation_msg);

        nlohmann::json telemetry_data_;
        telemetry_data_["AGV_Linear_Velocity"]=linvehvel_;
        telemetry_data_["AGV_Angular_Velocity"]=angvehvel_;
        telemetry_data_["AGV_Current_Position_x"]=xcor_;
        telemetry_data_["AGV_Current_Position_y"]=ycor_;
        telemetry_data_["AGV_Steering_Angle_Left"]=steerag_left_;
        telemetry_data_["AGV_Steering_Angle_Right"]=steerag_right_;

        std::string tele_topic = "fleet/agv_001/telemetry";
        std::string tele_payload = telemetry_data_.dump();
        auto telemetry_msg = mqtt::make_message(tele_topic,tele_payload);
        telemetry_msg->set_qos(0);
        telemetry_msg->set_retained(false);
        client_.publish(telemetry_msg);
    }


// NEW: ROS 2 publisher for fault injection commands.
// Declared before the MQTT client so it outlives the client.
rclcpp::Publisher<my_ros2_interfaces::msg::AgvFaultInjection>::SharedPtr faultcmdpub_;

mqtt::async_client client_;

my_ros2_interfaces::msg::AgvHealthState healthstate_;
std::string healthst_="UNDEFINED";//overall health status: normal/failop/error

my_ros2_interfaces::msg::AgvActvLidarChannel actvlidarchnl_;
std::string channelID_="UNDEFINED"; //init value sna
std::string primlidst_="UNDEFINED";
std::string seclidst_="UNDEFINED";

action_msgs::msg::GoalStatus nav2goalst_;
std::string navstate_="UNDEFINED";

nav_msgs::msg::Odometry navodomst_;
std::string vehstate_="UNDEFINED";
double linvehvel_=0.0;
double angvehvel_=0.0;

geometry_msgs::msg::PoseWithCovarianceStamped currpose_;
double xcor_=0.0;
double ycor_=0.0;

geometry_msgs::msg::PoseStamped currdestn_;
double dest_xcor_=0.0;
double dest_ycor_=0.0;

nav2_msgs::action::NavigateToPose_FeedbackMessage feedback_;
double dist_rem_=0.0;

sensor_msgs::msg::JointState steerag_;
double steerag_left_=0.0;
double steerag_right_=0.0;

rclcpp::Subscription<my_ros2_interfaces::msg::AgvHealthState>::SharedPtr healthstsub_;       //safety supervision
rclcpp::Subscription<my_ros2_interfaces::msg::AgvActvLidarChannel>::SharedPtr actvchnlsub_;

rclcpp::Subscription<action_msgs::msg::GoalStatusArray>::SharedPtr navgoalstsub_; //navigation information
rclcpp::Subscription<geometry_msgs::msg::PoseStamped>::SharedPtr currdestsub_;
rclcpp::Subscription<nav2_msgs::action::NavigateToPose_FeedbackMessage>::SharedPtr feedbacksub_;

rclcpp::Subscription<geometry_msgs::msg::PoseWithCovarianceStamped>::SharedPtr currpossub_;// telemtry information
rclcpp::Subscription<nav_msgs::msg::Odometry>::SharedPtr navodomsub_;
rclcpp::Subscription<sensor_msgs::msg::JointState>::SharedPtr steeragsub_;

rclcpp::TimerBase::SharedPtr mqtt_timer_;

};

int main(int argc, char **argv)
{
    rclcpp::init(argc, argv);
    auto node = std::make_shared<FleetMonitoringDashboard>();
    rclcpp::spin(node);
    rclcpp::shutdown();
    return 0;
}