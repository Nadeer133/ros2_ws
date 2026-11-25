# AGV — Dual-channel LiDAR debugging journal

**Date:** 25 November 2026  
**Environment:** ROS 2 Jazzy, Gazebo Harmonic, Nav2, AMCL, C++ safety supervision, front Ackermann steering and rear traction.  
**Outcome:** User confirmed successful navigation recovery after the final sequencing modification. This is a development record, not a safety certification or a complete validation report.

## 1. Starting point and regression strategy

The single-channel implementation already supported normal navigation, injected LiDAR communication loss, stopping, sensor recovery, automatic republication of the previous goal and resumed navigation. The new implementation added primary and secondary communication paths. Therefore, the debugging baseline was a previously working system, not a new Nav2 installation.

Previous data path:

```text
/scan_raw -> Fault Injector -> /scan -> AMCL / Nav2
                                  -> Safety Supervision (monitoring)
```

New data path:

```text
                         /scan_prim
                       /            \
/scan_raw -> Fault Injector          Safety Supervision -> /scan -> AMCL / Nav2
                       \            /
                         /scan_sec
```

Both channels originate from the same simulated LiDAR. This is communication-path redundancy, not independent physical sensor redundancy.

Fault commands: `0` normal, `1` primary interrupted, `2` both interrupted (the supplied injector suppresses both for other values too). Supervisor channel selection: `2` primary selected, `1` secondary selected, `0` neither selected. The value `2` does not prove that both channels are healthy.

**Debugging principle:** identify the changes relative to the working baseline; avoid changing URDF, AMCL, controller or Nav2 configuration without evidence.

## 2. Code inspection — stale secondary scan

The supplied fault injector contained this pattern:

```cpp
if (lidarfaultcmd_ == 0) {
    scandata_ = *scanrawdata_;
    scanprimpub_->publish(scandata_);
    scansecpub_->publish(scandata_);
} else if (lidarfaultcmd_ == 1) {
    scansecpub_->publish(scandata_);
}
```

**Finding:** during a primary-only fault, the secondary publisher sends the cached scan repeatedly. Its header timestamp and measurements do not advance, even though messages continue arriving. A reception watchdog can incorrectly regard this channel as healthy.

Suggested correction:

```cpp
scandata_ = *scanrawdata_;
if (lidarfaultcmd_ == 0) {
    scanprimpub_->publish(scandata_);
    scansecpub_->publish(scandata_);
} else if (lidarfaultcmd_ == 1) {
    scansecpub_->publish(scandata_);
}
```

Alternatively publish `*scanrawdata_` directly. Preserve the original acquisition timestamp; do not restamp stale measurements to hide their age.

The code defect was confirmed by inspection. Whether this correction was applied and independently tested was not explicitly recorded.

An earlier forwarding design also republished cached scans from a watchdog at a lower rate. The revised supervisor forwarded scans directly from the selected channel's subscription callback. This separates scan forwarding from periodic health assessment, although channel selection still depends on the watchdog.

## 3. TF and timestamp synchronization investigation

### Symptoms

- AMCL message filter reported scans older than the TF cache.
- TF extrapolation errors and repeated `TF_OLD_DATA` warnings for `base_footprint_link`.
- Global costmap could not find the `map` frame at the time of testing.
- RViz message filter queue filled.

These symptoms suggested a time-domain or transform availability problem, but did not identify its source. Initial investigation considered controller, AMCL, clock and TF configuration. The previously working navigation baseline made broad configuration changes inappropriate.

### Method A — inspect graph, QoS and simulation time

```bash
ros2 topic info /tf --verbose
ros2 topic info /scan --verbose
ros2 topic info /scan_raw --verbose
ros2 topic info /clock --verbose
ros2 topic hz /scan
ros2 node list
ros2 param get /controller_manager use_sim_time
ros2 param get /amcl use_sim_time
ros2 param get /robot_state_publisher use_sim_time
ros2 run tf2_ros tf2_echo odom base_footprint_link --ros-args -p use_sim_time:=true
```

Observations: expected TF publishers (AMCL, Ackermann controller, robot state publisher); `/scan` had one supervisor publisher and expected consumers; `/scan_raw` had one bridge publisher and one fault injector subscriber. The observed `/scan` rate was approximately 3.9 Hz in wall time. Simulation time was enabled for the checked core nodes. Actual launched node names were `/agv_faultinjector` and `/agv_safetysupervision`, not necessarily the names used in their C++ constructors.

A single ROS publisher does not rule out conflicting upstream Gazebo data. A wall-time topic rate also need not equal a simulation-time sensor rate.

### Method B — trace acquisition timestamps through every stage

```bash
ros2 topic echo /scan_raw --field header.stamp
ros2 topic echo /scan_prim --field header.stamp
ros2 topic echo /scan_sec --field header.stamp
ros2 topic echo /scan --field header.stamp
ros2 topic echo /clock --field clock
ros2 topic echo /ackermann_steering_controller/odometry --field header.stamp
ros2 topic echo /agv_healthstate
```

Sequential samples initially showed increasing scan stamps and normal health, but could not establish synchronization because the commands ran at different times. Simultaneous terminal observations showed:

| Signal | Observation 1 | Observation 2 |
|---|---:|---:|
| `/clock` | 745.999 s | 793.773 s |
| `/scan_raw` | — | 990.200 s |
| `/scan_prim` | — | 990.200 s |
| `/scan` | 962.700 s | 990.200 s |
| Controller odometry | 745.989 s | — |

The matching raw, primary and output stamps in observation 2 localized the discrepancy upstream of the two custom nodes. The supervisor was not manufacturing the future timestamps. Continuous terminal output can lag, so a further test was necessary.

### Method C — parallel one-shot samples

```bash
ros2 topic echo /clock --once --field clock &
ros2 topic echo /scan_raw --once --field header.stamp &
wait
```

Before cleanup: clock 832.899 s, raw scan 1012.900 s; difference 180.001 s. This strongly supported a real discrepancy rather than just scrolling terminal lag. Independent subscriptions are not perfectly synchronized, so this is not an exact latency measurement.

### Method D — inspect simulator processes

```bash
ps -ef | grep -E 'gz sim|gz-sim|parameter_bridge'
```

Two Gazebo servers were found:

| PID | Process | Start time |
|---|---|---|
| 510513 | Older `gz sim server` | 19:04 |
| 523791 | Current `gz sim server` | 19:34 |
| 523792 | Current Gazebo GUI | 19:34 |
| 523653 | ROS–Gazebo parameter bridge | 19:34 |

The leading explanation was a leftover server producing conflicting simulation data despite a single ROS bridge publisher. The exact upstream transport mechanism was not independently traced.

### Resolution — clean simulator restart

Stop the launch with Ctrl+C, inspect remaining processes, terminate the verified leftover server and relaunch normally. Historical command:

```bash
kill -TERM 510513
```

Use the actual current PID, not the historical PID. Only use `kill -9` as a last resort after verifying the process identity. Recheck with `ps -ef | grep 'gz sim server'`.

Parallel one-shot samples after restart:

| Signal | Before | After |
|---|---:|---:|
| Clock | 832.899 s | 33.208 s |
| Raw scan | 1012.900 s | 33.300 s |
| Absolute difference | 180.001 s | 0.092 s |

**Result:** timestamp alignment recovered after restart. The duplicate server explanation is strongly supported, but a final process listing was not supplied in the recorded exchange. No Nav2 configuration changes were needed for this issue.

## 4. Custom health message could not be echoed

```text
The message type 'my_ros2_interfaces/msg/AgvHealthState' is invalid
```

ROS discovery can expose a topic even when the local CLI cannot load its custom interface. The leading explanation was an unsourced workspace in the terminal.

```bash
source ~/ros2_ws/install/setup.bash
ros2 interface show my_ros2_interfaces/msg/AgvHealthState
ros2 topic echo /agv_healthstate
```

If still invalid, check the installed package and rebuild the interface if necessary:

```bash
ros2 pkg prefix my_ros2_interfaces
cd ~/ros2_ws
colcon build --symlink-install --packages-select my_ros2_interfaces
source install/setup.bash
```

The specific fix was not explicitly confirmed. This error is distinct from sensor timing and recovery logic.

## 5. Main recovery regression — goal published before scan forwarding resumes

### Symptom

After a dual-channel fault, the robot stopped and the supervisor detected recovery and republished the last goal. Nav2 accepted the goal but immediately aborted it:

```text
Sensor recovered. Republishing last navigation goal.
Received a goal, begin computing control effort.
Transform data too old when converting from map to odom
Failed to transform end pose to global frame
```

First observed data time: 359.467 s; transform time: 356.800 s; difference: 2.667 s.

Initially a 3–5 second non-blocking delay was suggested as a diagnostic experiment, or checking TF readiness as a robust solution. The user correctly challenged why this would be necessary when the single-channel version worked. The investigation returned to the architectural regression rather than applying an arbitrary delay. No such delay was reported as implemented.

### Method A — inspect recovery ordering in C++

The primary callback stores incoming data and updates its reception time, but only forwards scans when primary is selected:

```cpp
last_primcommand_time = std::chrono::steady_clock::now();
primscandata_ = *primscan_;
if (active_channel_ == 2) {
    scanpub_->publish(primscandata_);
}
```

During dual-channel failure the watchdog sets `active_channel_ = 0`. The first recovered primary callback can therefore receive and cache a scan without forwarding it. The next watchdog callback selects primary (`active_channel_ = 2`) and immediately republishes the goal if `fault_occured_ && goal_received_ && glstatus_ == 6`. The next scan callback forwards a scan only afterwards.

Previously the fault injector resumed `/scan` independently of the watchdog's recovery decision. AMCL had an opportunity to process a recovered scan before the supervisor republished the goal. This was not a formal synchronization guarantee, but explains why the regression became visible after moving scan forwarding into the supervisor.

### Method B — correlate scan and TF timestamps with navigation logs

Run simultaneously, inject a dual-channel fault, then clear it:

```bash
ros2 topic echo /scan --field header.stamp
ros2 run tf2_ros tf2_echo map odom --ros-args -p use_sim_time:=true
```

Keep the launch terminal visible for watchdog, collision monitor and Nav2 messages.

| Simulation timestamp | Evidence |
|---:|---|
| 38.400 s | Last observed scan before interruption |
| 39.400 s | Last available AMCL transform; repeated during fault |
| 41.939 s | Nav2 data time when recovery navigation fails |
| 42.000 s | First observed recovered `/scan` message |
| 43.000 s | AMCL transform advances again |
| 43.500–44.500 s | Transform timestamps continue advancing |

Nav2 reported a 2.539 s difference between data time and transform time, then aborted `follow_path` and `navigate_to_pose`. Collision monitor also reported stale scan data, then returned to normal operation once fresh scans arrived.

The scan and transform timestamps differ by approximately one second, consistent with AMCL future-dating its transform by a transform tolerance; the actual parameter was not checked. These timestamps are not wall-clock event times. The first observed scan is not necessarily the first delivered scan, but the code ordering and combined logs strongly support the sequencing diagnosis.

### Resolution — forward the cached recovered scan before the goal

The following modification was proposed inside the healthy-primary branch, after `active_channel_ = 2`:

```cpp
if (fault_occured_ && goal_received_ && glstatus_ == 6)
{
    scanpub_->publish(primscandata_);  // Forward recovered scan first

    fault_occured_ = false;
    lastgoal_.header.stamp = this->now();
    goalposepub_->publish(lastgoal_);

    RCLCPP_INFO(this->get_logger(),
        "Sensor recovered. Republishing last navigation goal.");
}
```

**Observed result:** user reported “now it worked” immediately after this recommendation. The exact final edited source was not supplied for inspection. The result supports the recovery-order diagnosis.

### Why this is not yet a guaranteed recovery mechanism

Publishing a scan before a goal does not guarantee AMCL processes the scan before Nav2 processes the goal. Different nodes execute asynchronously. A successful test does not eliminate the race condition.

Suggested future improvement (not implemented or adopted here): separate communication recovery from navigation readiness. Resume forwarding fresh scans, wait non-blockingly for an appropriate fresh `map -> odom` transform and other required readiness conditions, then republish the goal once. Use simulation time consistently for message/TF age and a steady clock for wall-time reception watchdogs. Account for AMCL's transform tolerance rather than treating any future-dated TF as invalid. Keep motion inhibited until recovery conditions are satisfied.

## 6. Regression test checklist

| Test | Expected result | Recorded status |
|---|---|---|
| Normal navigation, command 0 | Primary forwards fresh scans | Previously working baseline; dual-channel navigation observed |
| Primary failure, command 1 | Secondary forwards fresh measurements; navigation continues | Not independently confirmed after stale-cache correction |
| Primary restoration, command 0 | Primary selected again | Not independently confirmed |
| Dual failure, command 2 | Stop and report fault | Observed in logs |
| Dual recovery, command 0 | Restore scans, localization and previous goal | User confirmed success after sequencing fix |
| Repeated recovery / varied fault duration | No race or unintended motion | Pending validation |
| Secondary-only fault | Degraded health reported while primary remains usable | Not covered by supplied injector logic |

Additional code-review concerns, not established causes of the observed regression: `status_list.back()` needs an empty check and does not reliably identify the intended goal UUID; primary-only fault sets the same recovery flag as a dual fault; recovery through secondary alone is not handled by the shown goal-republication branch; direct STOP publication can compete with Nav2 commands. These should be considered in future validation, not confused with the confirmed debugging results.

## 7. Lessons and reusable diagnostic workflow

1. Start from the last known working architecture and identify the actual changes.
2. Separate message arrival, measurement freshness, transform freshness and navigation readiness.
3. Trace header timestamps upstream to downstream before changing parameters.
4. Compare clocks concurrently; sequential samples and scrolling terminals can mislead.
5. Inspect ROS graph endpoints, QoS, node names and simulator processes. A single ROS publisher is not proof of a single upstream simulator.
6. Correlate application logs with scan and TF data, and distinguish simulation timestamps from wall-time logger timestamps.
7. Inspect callback ordering and cached data. A timer-based state transition can introduce a race even when every individual callback is correct.
8. Make one targeted change, retest, and distinguish a successful experiment from a robust design guarantee.

**Project record:** this journal documents actual debugging and reported outcomes only. It does not change the official project schedule or establish that all dual-channel safety requirements have been verified.
