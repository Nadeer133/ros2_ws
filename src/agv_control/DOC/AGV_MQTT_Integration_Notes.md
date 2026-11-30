# MQTT and ROS 2 Integration — Technical Learning Notes

**Project:** Autonomous Ground Vehicle and Safety Supervision  
**Module:** Fleet Monitoring Dashboard  
**Date:** November 30, 2026  
**Status:** Backend build successful; runtime verification pending.

## 1. Objective and architecture

Provide a read-only web dashboard for safety supervision, navigation and vehicle telemetry. ROS 2 remains responsible for robot operation; MQTT transports monitoring information externally.

```text
ROS 2 topics → C++ fleet_monitor → JSON → Mosquitto (TCP 1883)
                                            ↓
                              MQTT over WebSocket (planned 9001)
                                            ↓
                                     Browser dashboard
```

The dashboard is not part of the safety-critical command path. Independence from broker or dashboard failures is a design objective, not yet a verified result. The topic hierarchy supports future fleet expansion, but only one AGV is implemented.

## 2. MQTT fundamentals

MQTT is a lightweight broker-based publish/subscribe protocol. Publishers send payloads to named topics; the broker distributes them to matching subscribers. Unlike typical ROS 2 DDS communication, MQTT uses a central broker and does not prescribe ROS-style message types.

| Term | Meaning |
|---|---|
| Broker | Receives and distributes messages (Mosquitto) |
| Publisher | Sends messages (C++ bridge) |
| Subscriber | Receives matching messages (dashboard) |
| Topic | Hierarchical routing name |
| Payload | Application-defined bytes, here serialized JSON |
| Client ID | Identifies a client session; simultaneous clients need distinct IDs |

## 3. Mosquitto setup and CLI experiments

```bash
sudo apt install mosquitto mosquitto-clients
systemctl status mosquitto
sudo systemctl start mosquitto
```

The local broker address is `tcp://localhost:1883`. `localhost` normally resolves to a loopback address such as `127.0.0.1`; `hostname -I` displays non-loopback addresses. LAN access additionally requires appropriate listener, firewall and authentication settings. Keep the current demo local rather than exposing an unauthenticated broker.

Subscriber:
```bash
mosquitto_sub -h localhost -t 'fleet/agv_001/health' -v
```
Publisher:
```bash
mosquitto_pub -h localhost -t 'fleet/agv_001/health' -m 'NORMAL'
```

Flags: `-h` host, `-p` port, `-t` topic, `-m` payload, `-q` QoS, `-r` retain, `-v` show topic and payload, `-d` debug.

### Wildcards

```bash
mosquitto_sub -t 'fleet/+/health'
mosquitto_sub -t 'fleet/agv_001/#' -v
mosquitto_sub -t 'fleet/#' -v
```

`+` matches one topic level; `#` matches remaining levels. Wildcards belong in subscription filters, not published topic names.

### QoS

| Level | Delivery semantics |
|---|---|
| 0 | At most once; no delivery acknowledgement |
| 1 | At least once; PUBACK; duplicates possible |
| 2 | Exactly once between MQTT peers; extra exchanges |

```bash
mosquitto_pub -t 'fleet/agv_001/health' -m 'NORMAL' -q 1 -d
```

The QoS 1 debug experiment demonstrated PUBACK. A broker acknowledgement does not prove that the browser processed the message.

### Retained messages

```bash
mosquitto_pub -t 'fleet/agv_001/health' -m 'NORMAL' -r
```

The broker stores the last retained message for a topic and sends it to new matching subscribers. Retained state can be stale and does not prove the publisher is online. Clear old retained telemetry when needed:

```bash
mosquitto_pub -t 'fleet/agv_001/telemetry' -n -r
```

CLI communication, wildcards, QoS and retain experiments were completed.

## 4. Paho MQTT C++ integration

```bash
sudo apt install libpaho-mqtt-dev libpaho-mqttpp-dev nlohmann-json3-dev
```

Observed versions: Paho C 1.3.13, Paho C++ 1.2.0, nlohmann JSON 3.11.3. Paho C++ wraps and depends on Paho C. Mosquitto is the broker, not the C++ client library.

### Standalone publisher (tested)

```cpp
#include <mqtt/client.h>
int main() {
    mqtt::client client("tcp://localhost:1883", "agv_001");
    client.connect();
    auto message = mqtt::make_message("fleet/agv_001/health", "NORMAL");
    message->set_qos(1);
    message->set_retained(true);
    client.publish(message);
    client.disconnect();
}
```

```bash
g++ mqtt_publisher.cpp -o mqtt_publisher -lpaho-mqttpp3 -lpaho-mqtt3as
```

The first library is Paho C++; the second is the asynchronous SSL-capable Paho C library. Linking an SSL-capable library does not make the current TCP connection encrypted.

### Synchronous versus asynchronous

`mqtt::client` offers blocking operations. `mqtt::async_client` generally returns operation tokens before completion, making it suitable for periodic ROS 2 telemetry. Calling `wait()` on a token blocks. Asynchronous operation failures still need handling.

```cpp
#include <mqtt/async_client.h>
// Class member:
mqtt::async_client client_;
// Constructor initializer:
// client_("tcp://localhost:1883", "agv_001")
// Constructor body:
mqtt::connect_options conn_opts;
conn_opts.set_automatic_reconnect(true);
client_.connect(conn_opts);
```

Connection options can be local to the constructor. Automatic reconnect is intended to recover an established connection after loss; initial connection failure must be handled separately. Before publishing, check `client_.is_connected()`. This does not eliminate races or asynchronous failures.

## 5. JSON serialization

```cpp
#include <nlohmann/json.hpp>
nlohmann::json health_data;
health_data["AGV_Health"] = "NORMAL";
health_data["AGV_Active_LidarChannel"] = "1:PRIMARY";
std::string payload = health_data.dump();
auto message = mqtt::make_message("fleet/agv_001/health", payload);
message->set_qos(1);
message->set_retained(true);
client_.publish(message);
```

JSON groups heterogeneous values (numbers, strings, booleans, etc.) in one object. `dump()` serializes the object into a string. The broker need not interpret its contents. In JavaScript, `JSON.parse(message.toString())` reconstructs the object. nlohmann JSON is header-only; its CMake interface target supplies usage requirements rather than a compiled JSON library.

## 6. ROS 2 telemetry bridge

- Package: `agv_control`
- Source: `src/AGV_FleetMonitoringDashboard.cpp`
- Executable: `AGV_FleetMonitoringDashboard`
- Class: `FleetMonitoringDashboard`
- Node: `fleet_monitor`

| Subscription | Message type | Data |
|---|---|---|
| `/agv_healthstate` | `AgvHealthState` | Safety state |
| `/agv_actvlidarchnl` | `AgvActvLidarChannel` | Active channel |
| `/navigate_to_pose/_action/status` | `GoalStatusArray` | Navigation status |
| `/ackermann_steering_controller/odometry` | `Odometry` | Linear/angular velocity |
| `/goal_pose` | `PoseStamped` | Destination |
| `/navigate_to_pose/_action/feedback` | `NavigateToPose_FeedbackMessage` | Remaining distance |
| `/amcl_pose` | `PoseWithCovarianceStamped` | Current map position |
| `/joint_states` | `JointState` | Steering angles |

Callbacks update member variables. A timer groups them into three JSON messages every 500 ms (2 Hz per topic, nominally six messages per second). This separates acquisition frequency from network publication frequency.

```cpp
#include <chrono>
using namespace std::chrono_literals;
// Constructor:
timer_ = this->create_wall_timer(
    500ms, std::bind(&FleetMonitoringDashboard::publishMQTTData, this));
// Class member:
rclcpp::TimerBase::SharedPtr timer_;
```

The steering callback finds joints by name, not fixed array index, and checks position array bounds. Joint names: `front_left_rack_steering_support_joint` and `front_right_rack_steering_support_joint`.

Movement is determined by `std::abs(linvehvel_) > 0.01` (m/s). Navigation statuses handled in reviewed code: 2 EXECUTING, 4 SUCCEEDED, 6 ABORTED.

## 7. MQTT payload contract

Examples below are illustrative, not measured simulation data. Preserve exact key names in the frontend.

### `fleet/agv_001/health`

```json
{"AGV_Health":"NORMAL","AGV_Lidar_PrimChannel":"HEALTHY","AGV_Lidar_SecChannel":"STANDBY","AGV_Active_LidarChannel":"1:PRIMARY"}
```

| Health | Primary | Secondary | Active channel |
|---|---|---|---|
| NORMAL | HEALTHY | STANDBY | 1:PRIMARY |
| FAIL_OP | FAULTY | HEALTHY | 2:SECONDARY |
| ERROR | FAULTY | FAULTY | 0:INVALID |

Secondary health is evaluated on demand when primary fails, not continuously verified during NORMAL. STANDBY must not be represented as verified HEALTHY. This is communication-channel redundancy from a shared simulated LiDAR, not independent physical sensor redundancy.

### `fleet/agv_001/navigation`

```json
{"AGV_Navigation_Status":"EXECUTING","AGV_Vehicle_Status":"MOVING","AGV_Destination_Position_x":8.0,"AGV_Destination_Position_y":4.0,"AGV_Distance_Remaining":5.2}
```

### `fleet/agv_001/telemetry`

```json
{"AGV_Linear_Velocity":0.8,"AGV_Angular_Velocity":0.15,"AGV_Current_Position_x":2.4,"AGV_Current_Position_y":1.8,"AGV_Steering_Angle_Left":0.12,"AGV_Steering_Angle_Right":0.10}
```

Positions and distance are in metres, linear velocity in m/s, angular velocity in rad/s, steering angles in radians. Frontend can combine coordinates and convert radians to degrees (`radians * 180 / Math.PI`).

### Publishing and heartbeat strategy

Recommended settings discussed: health/navigation QoS 1 retained; telemetry QoS 0 non-retained. The last fully reviewed code used QoS 1 retained for all three, so verify final settings. Dashboard should wait for fresh telemetry, then mark monitoring offline after three seconds without it. Ignore old retained telemetry on subscription. This measures monitoring-stream availability, not complete robot health. No separate online topic or Last Will required for current design.

## 8. Library integration: headers, compilation and linking

`#include` exposes declarations, definitions and templates to the compiler. Compilation produces object files; linking resolves external implementations into an executable. A header can be found and compilation succeed while linking fails with undefined references.

```text
.cpp → preprocessing → compilation/assembly → .o → linking with libraries → executable
```

Paho is a compiled library. nlohmann JSON is header-only. Both expose CMake targets.

### Dependency names are not interchangeable

| Layer | Paho C++ | JSON |
|---|---|---|
| Ubuntu package | libpaho-mqttpp-dev | nlohmann-json3-dev |
| rosdep key | libpaho-mqttpp-dev | nlohmann-json-dev |
| CMake package | PahoMqttCpp | nlohmann_json |
| CMake target | PahoMqttCpp::paho-mqttpp3 | nlohmann_json::nlohmann_json |
| Header | mqtt/async_client.h | nlohmann/json.hpp |

### package.xml

```xml
<depend>libpaho-mqttpp-dev</depend>
<depend>nlohmann-json-dev</depend>
```

Keep the existing ROS dependencies: rclcpp, my_ros2_interfaces, sensor_msgs, geometry_msgs, action_msgs, nav_msgs, nav2_msgs, plus those required by other executables.

### Corrected CMake configuration

```cmake
find_package(PahoMqttCpp REQUIRED)
find_package(nlohmann_json REQUIRED)

add_executable(AGV_FleetMonitoringDashboard src/AGV_FleetMonitoringDashboard.cpp)
ament_target_dependencies(AGV_FleetMonitoringDashboard
    rclcpp my_ros2_interfaces sensor_msgs geometry_msgs action_msgs nav_msgs nav2_msgs
)
target_link_libraries(AGV_FleetMonitoringDashboard
    PahoMqttCpp::paho-mqttpp3
    nlohmann_json::nlohmann_json
)
```

Include `AGV_FleetMonitoringDashboard` in the existing `install(TARGETS ... DESTINATION lib/${PROJECT_NAME})` block, before `ament_package()`.

### Why explicit target_link_libraries was needed

`find_package()` locates and loads package configuration. It does not automatically attach libraries to every executable. `ament_target_dependencies()` consumes dependency information exported in supported formats and performs linking where appropriate. Previous ROS packages and OpenCV exported compatible information. In this build, passing PahoMqttCpp to ament did not link the required MQTT implementations. Explicit imported targets supply library locations, include paths and transitive dependencies. This is not a universal rule separating ROS and non-ROS libraries; export conventions determine what works.

## 9. Troubleshooting history

### Error 1 — rosdep not initialized

**Problem:** dependency resolution failed before initialization.

**Resolution:**
```bash
sudo rosdep init
rosdep update
rosdep resolve libpaho-mqttpp-dev
rosdep resolve nlohmann-json-dev
```

**Observed result:** the keys resolved to apt packages `libpaho-mqttpp-dev` and `nlohmann-json3-dev` respectively.

**Learning:** package.xml declares dependencies; rosdep maps keys to system packages; CMake configures compilation/linking. These are separate operations.

For future workspace setup:
```bash
rosdep install --from-paths src --ignore-src -r -y
```

### Error 2 — Incorrect timer binding

**Observed error:** `static assertion failed: Wrong number of arguments for pointer-to-member`, at line 32 of AGV_FleetMonitoringDashboard.cpp.

**Root cause:** non-static member function bound without an object.

```cpp
// Incorrect:
std::bind(&FleetMonitoringDashboard::publishMQTTData)
// Correct:
std::bind(&FleetMonitoringDashboard::publishMQTTData, this)
```

`this` identifies the current object; the callback effectively calls `this->publishMQTTData()`. No `_1` placeholder is required because the timer callback receives no message argument. Subscription callbacks receiving messages use `_1`.

`500ms` is equivalent to `std::chrono::milliseconds(500)` with `<chrono>` and `using namespace std::chrono_literals;`. It was not the cause of the error.

**Verification:** build progressed to linking.

### Error 3 — Undefined references to Paho functions

**Observed errors:**
```text
undefined reference to mqtt::async_client::async_client(...)
undefined reference to mqtt::connect_options::connect_options()
undefined reference to mqtt::async_client::publish(...)
undefined reference to MQTTAsync_isConnected
undefined reference to MQTTProperties_free
undefined reference to MQTTReasonCode_toString
collect2: error: ld returned 1 exit status
```

**Root cause:** the original CMake file listed PahoMqttCpp and nlohmann_json in `ament_target_dependencies()` but had no explicit `target_link_libraries()` for the dashboard. The compiler recognized the headers, but the linker could not resolve Paho C++ and C symbols.

**Resolution:** use the corrected CMake configuration in section 8. The imported Paho target is intended to propagate the required C dependency. Explicit raw library names `paho-mqttpp3` and `paho-mqtt3as` were also discussed as a diagnostic alternative, not the preferred imported-target configuration.

**Verification:** user confirmed successful compilation after the troubleshooting exchange. The final edited CMake file was not independently inspected.

### Diagnostic reference

| Error | Investigate |
|---|---|
| Header not found | Installation/include paths |
| Wrong number of arguments | Function signature/callback binding |
| Undefined reference | Library linking or missing implementation |
| Package configuration not found | CMake discovery/installation |

```bash
colcon build --packages-select agv_control
cat build/agv_control/CMakeFiles/AGV_FleetMonitoringDashboard.dir/link.txt
cmake --build build/agv_control --verbose
ldd install/agv_control/lib/agv_control/AGV_FleetMonitoringDashboard
```

The last three commands are useful future diagnostics; they were not needed to resolve the observed build error.

## 10. Runtime verification and browser integration

```bash
# Terminal 1
systemctl status mosquitto
mosquitto_sub -h localhost -t 'fleet/agv_001/#' -v
# Terminal 2
cd ~/ros2_ws
source install/setup.bash
ros2 run agv_control AGV_FleetMonitoringDashboard
```

Run the AGV simulation and confirm three valid JSON topics, correct values, and periodic updates. Test normal operation, primary failure, dual-channel failure and recovery. Test broker interruption and restoration, ensuring robot operation remains independent of monitoring.

Browser integration is planned through Mosquitto MQTT-over-WebSocket listener (proposed port 9001), MQTT.js, HTML/CSS/JavaScript and Vite. Browser cannot directly use the raw TCP MQTT connection. Frontend subscribes to `fleet/agv_001/#`, parses JSON and updates displays. WebSocket setup and frontend remain pending.

## 11. Known limitations and verification status

- `status_list.back()` does not guarantee latest active goal identification; UUID/timestamp tracking is a possible improvement.
- Other action states and stale remaining-distance values need consideration.
- Zero-initialized numeric fields may appear valid before source data arrives.
- ROS subscription QoS compatibility and source freshness need runtime verification.
- Initial broker connection failure, asynchronous errors and reconnection need testing.
- Shared LiDAR source and bridge are common failure points.
- Local demo has no implemented external network authentication/encryption.

| Activity | Status |
|---|---|
| MQTT CLI experiments | Completed |
| Standalone C++ publisher | Completed |
| rosdep resolution | Completed |
| ROS 2 bridge compilation/linking | Successful, user confirmed |
| Live JSON publication and value validation | Pending |
| Broker loss/reconnection and safety isolation | Pending |
| WebSocket and dashboard | Pending |
| End-to-end fault/recovery display | Pending |

These limitations are documentation and verification items, not automatic additions to project scope. No official schedule changes are adopted.

## 12. Key learning summary

MQTT decouples publishers and subscribers through a broker. JSON provides a structured payload contract. Timer-driven publishing separates ROS data collection from network traffic. Headers are not a substitute for linking compiled libraries. CMake package discovery is distinct from associating a library target with an executable. rosdep keys, apt names and CMake targets belong to different layers. Successful compilation is an important milestone but does not prove runtime correctness.
