cmake_minimum_required(VERSION 3.8)
project(agv_control)

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# find dependencies
find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(geometry_msgs REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(OpenCV REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(std_msgs REQUIRED)
find_package(my_ros2_interfaces REQUIRED)
find_package(action_msgs REQUIRED)
find_package(nav_msgs REQUIRED)
find_package(nav2_msgs REQUIRED)
find_package(PahoMqttCpp REQUIRED)
find_package(nlohmann_json REQUIRED)


add_executable(AGV_ObjectDetectionNode src/AGV_ObjectDetectionNode.cpp)
ament_target_dependencies(AGV_ObjectDetectionNode rclcpp sensor_msgs OpenCV cv_bridge)
add_executable(OpenCVDetctStopSign src/OpenCVDetctStopSign.cpp)
ament_target_dependencies(OpenCVDetctStopSign OpenCV)
add_executable(AGV_StampedVelocityConverter src/AGV_StampedVelocityConverter.cpp)
ament_target_dependencies(AGV_StampedVelocityConverter rclcpp geometry_msgs)
add_executable(AGV_FaultInjector src/AGV_FaultInjector.cpp)
ament_target_dependencies(AGV_FaultInjector rclcpp sensor_msgs my_ros2_interfaces)
add_executable(AGV_SafetySupervision src/AGV_SafetySupervision.cpp)
ament_target_dependencies(AGV_SafetySupervision rclcpp my_ros2_interfaces sensor_msgs geometry_msgs action_msgs)
add_executable(AGV_FleetMonitoringDashboard src/AGV_FleetMonitoringDashboard.cpp)
ament_target_dependencies(AGV_FleetMonitoringDashboard rclcpp my_ros2_interfaces sensor_msgs geometry_msgs action_msgs nav_msgs nav2_msgs PahoMqttCpp nlohmann_json)

target_link_libraries(AGV_FleetMonitoringDashboard
    PahoMqttCpp::paho-mqttpp3
    nlohmann_json::nlohmann_json
)

install(TARGETS
  AGV_ObjectDetectionNode
  OpenCVDetctStopSign
  AGV_StampedVelocityConverter
  AGV_FaultInjector
  AGV_SafetySupervision
  AGV_FleetMonitoringDashboard
  DESTINATION lib/${PROJECT_NAME}
)

ament_package()
