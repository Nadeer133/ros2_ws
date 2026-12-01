# AGV supervision dashboard
Local simulation frontend for the supplied ROS 2 C++ MQTT bridge. No backend changes required.

## Run
From the dashboard directory, run `npm install` then `npm run dev`. Open the local address printed by Vite (normally http://127.0.0.1:5173). Start the existing ROS 2 simulation and fleet_monitor node. Mosquitto must listen on localhost ports 1883 (MQTT) and 9001 (WebSocket). Stop Vite with Ctrl+C.

## Contract
Subscribes to fleet/agv_001/{health,navigation,telemetry}; exact JSON keys are in src/main.js. Publishes plain strings 0, 1, 2 to fleet/agv_001/commands/fault with QoS 1 and retain false. The bridge forwards to /agv_fault_command using AgvFaultInjection. Broker acknowledgement does not confirm ROS execution.

## Interpretation
Online means recent non-retained telemetry from the bridge, not verified sensor freshness. Backend initializes numbers to zero and does not expose per-source validity, so zero may be an initial or last-reported value. Navigation status is limited to backend-supported states. Secondary standby is not verified healthy. Events are session-only. No physical redundancy or safety certification is claimed. Local anonymous broker is for simulation only; do not expose to external networks. Fault commands are not queued by the UI while offline; MQTT QoS 1 can retransmit an in-flight command on reconnect.

## Verification
Observe normal navigation, request primary failure, dual failure, then restore. Verify actual Gazebo motion and supervisor state; do not infer success from button acknowledgement. Stop the bridge and confirm telemetry offline after about three seconds. No live ROS or broker testing was performed in the generation environment.
