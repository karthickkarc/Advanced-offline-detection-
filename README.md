ESP32 Advanced Offline Detection — Wokwi Simulation
A fault-tolerant ESP32 monitoring demo that detects connectivity failures, displays ONLINE / DEGRADED / OFFLINE states, raises different buzzer alerts, stores missed sensor readings in SPIFFS, and synchronizes buffered records after reconnection.
Features
ONLINE: Wi-Fi and MQTT are connected.
DEGRADED: Wi-Fi is connected, but MQTT is unavailable.
OFFLINE: Wi-Fi is unavailable. OLED displays LOGGING OFFLINE.
DHT22 readings are sampled every 5 seconds.
Offline readings are appended to /offline_queue.jsonl in SPIFFS.
Reconnection uses exponential backoff, capped at 60 seconds.
Buffered records are published after MQTT reconnects; unsent records remain stored.
Separate LEDs and buzzer patterns indicate the state.
Buttons inject Wi-Fi/MQTT failures so the behaviour can be demonstrated in Wokwi.
Wokwi wiring
Component
ESP32 pin
DHT22 data
GPIO 15
OLED SDA / SCL
GPIO 21 / GPIO 22
Buzzer +
GPIO 26
ONLINE / DEGRADED / OFFLINE LEDs
GPIO 18 / 19 / 23
Wi-Fi fault button
GPIO 32
MQTT fault button
GPIO 33
Clear faults button
GPIO 25
The buttons are wired active-low using the ESP32 internal pull-ups. Press once to toggle a simulated fault. Press Clear faults to restore both links.
Run in Wokwi
Create a new ESP32 project at https://wokwi.com/projects/new/esp32.
Replace sketch.ino and diagram.json with the files in this repository.
Add the libraries listed in libraries.txt through the Wokwi Library Manager.
Start the simulation and open the Serial Monitor (115200 baud).
Wokwi's simulated Wi-Fi network is Wokwi-GUEST with no password.
The demo publishes to the public HiveMQ broker at broker.hivemq.com:1883.
Demo procedure
Start simulation. Wait for Wi-Fi and MQTT to connect. OLED should show ONLINE.
Press MQTT fault. The MQTT client is deliberately disconnected; state becomes DEGRADED, two short beeps sound, and sensor records are written to SPIFFS.
Press MQTT fault again. The device retries MQTT and uploads queued records.
Press Wi-Fi fault. State becomes OFFLINE, OLED displays LOGGING OFFLINE, three short beeps sound, and readings continue to be buffered.
Press Clear faults. Wi-Fi and MQTT reconnect; queued readings are synchronized.
Inspect the Serial Monitor for [BUFFER], [SYNC], and [STATE] messages.
MQTT topic
srm/esp32/fault_tolerant/demo01
Payload example:
{"uptime_ms":15000,"temperature_c":28.0,"humidity_pct":65.0}
Subscribe to the topic using an MQTT client to observe live and recovered messages.
Project structure
.
├── sketch.ino
├── diagram.json
├── libraries.txt
├── wokwi.toml
├── .gitignore
└── README.md
Important engineering notes
This is an educational simulation. The public MQTT broker is unauthenticated and messages are not private or guaranteed to persist.
SPIFFS buffering is local to the simulated ESP32 filesystem. It is not a substitute for a production-grade durable message queue.
The current demo uses MQTT QoS 0. For production, use authenticated TLS, QoS 1, message IDs, acknowledgements, duplicate handling, bounded queue management, watchdog supervision, and power-failure testing.
DEGRADED specifically represents Wi-Fi up / MQTT down; OFFLINE represents Wi-Fi down. This makes the two fault types distinguishable during the demo.
