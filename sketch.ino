#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>
#include <SPIFFS.h>
#include <FS.h>

#define DHTPIN 15
#define DHTTYPE DHT22
#define BUZZER_PIN 26
#define LED_ONLINE 18
#define LED_DEGRADED 19
#define LED_OFFLINE 23
#define BTN_WIFI 32
#define BTN_MQTT 33
#define BTN_CLEAR 25

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDR 0x3C

const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";
const char* MQTT_HOST = "broker.hivemq.com";
const uint16_t MQTT_PORT = 1883;
const char* MQTT_TOPIC = "srm/esp32/fault_tolerant/demo01";

const unsigned long SAMPLE_INTERVAL_MS = 5000;
const unsigned long WIFI_RETRY_BASE_MS = 2000;
const unsigned long MQTT_RETRY_BASE_MS = 2000;
const unsigned long MAX_BACKOFF_MS = 60000;
const char* QUEUE_FILE = "/offline_queue.jsonl";

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
DHT dht(DHTPIN, DHTTYPE);

enum LinkState { ONLINE, DEGRADED, OFFLINE };
LinkState currentState = OFFLINE;

bool simulateWiFiFailure = false;
bool simulateMQTTFailure = false;
bool spiffsReady = false;
bool oledReady = false;

unsigned long lastSample = 0;
unsigned long nextWiFiAttempt = 0;
unsigned long nextMQTTAttempt = 0;
unsigned long wifiBackoff = WIFI_RETRY_BASE_MS;
unsigned long mqttBackoff = MQTT_RETRY_BASE_MS;
unsigned long lastButtonScan = 0;
unsigned long lastBuzzer = 0;

bool prevWiFiButton = HIGH, prevMQTTButton = HIGH, prevClearButton = HIGH;
unsigned long lastDebounce = 0;

String makeRecord(float temperature, float humidity) {
  String record = "{\"uptime_ms\":" + String(millis()) +
                  ",\"temperature_c\":" + String(temperature, 1) +
                  ",\"humidity_pct\":" + String(humidity, 1) + "}";
  return record;
}

void storeOfflineRecord(const String& record) {
  if (!spiffsReady) return;
  File f = SPIFFS.open(QUEUE_FILE, FILE_APPEND);
  if (!f) {
    Serial.println("[BUFFER] Failed to open SPIFFS queue");
    return;
  }
  f.println(record);
  f.close();
  Serial.println("[BUFFER] Stored locally: " + record);
}

size_t queuedRecords() {
  if (!spiffsReady || !SPIFFS.exists(QUEUE_FILE)) return 0;
  File f = SPIFFS.open(QUEUE_FILE, FILE_READ);
  if (!f) return 0;
  size_t count = 0;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    if (line.length() > 2) count++;
  }
  f.close();
  return count;
}

void publishAndRemoveQueuedRecords() {
  if (!spiffsReady || !mqtt.connected() || !SPIFFS.exists(QUEUE_FILE)) return;

  File in = SPIFFS.open(QUEUE_FILE, FILE_READ);
  if (!in) return;
  String remaining = "";
  size_t sent = 0;

  while (in.available()) {
    String line = in.readStringUntil('\n');
    line.trim();
    if (line.length() < 3) continue;

    // QoS 0 public-broker demo. Retain unsent records for the next retry.
    if (mqtt.publish(MQTT_TOPIC, line.c_str())) {
      sent++;
      Serial.println("[SYNC] Uploaded buffered record: " + line);
      delay(30);
    } else {
      remaining += line + "\n";
    }
  }
  in.close();

  File out = SPIFFS.open(QUEUE_FILE, FILE_WRITE);
  if (out) {
    if (remaining.length()) out.print(remaining);
    out.close();
  }
  if (sent) Serial.printf("[SYNC] Uploaded %u queued record(s)\n", (unsigned)sent);
}

void publishLiveRecord(const String& record) {
  if (mqtt.connected() && !simulateMQTTFailure) {
    if (!mqtt.publish(MQTT_TOPIC, record.c_str())) storeOfflineRecord(record);
  } else {
    storeOfflineRecord(record);
  }
}

void updateState() {
  bool wifiUp = WiFi.status() == WL_CONNECTED && !simulateWiFiFailure;
  bool mqttUp = mqtt.connected() && !simulateMQTTFailure;

  LinkState newState;
  if (!wifiUp) newState = OFFLINE;
  else if (!mqttUp) newState = DEGRADED;
  else newState = ONLINE;

  if (newState != currentState) {
    currentState = newState;
    Serial.print("[STATE] ");
    Serial.println(currentState == ONLINE ? "ONLINE" :
                   currentState == DEGRADED ? "DEGRADED" : "OFFLINE");
  }

  digitalWrite(LED_ONLINE, currentState == ONLINE);
  digitalWrite(LED_DEGRADED, currentState == DEGRADED);
  digitalWrite(LED_OFFLINE, currentState == OFFLINE);
}

void soundAlert() {
  // Distinct alert patterns: OFFLINE = three short beeps; DEGRADED = two.
  if (millis() - lastBuzzer < 2500) return;
  lastBuzzer = millis();

  if (currentState == OFFLINE) {
    for (int i = 0; i < 3; i++) {
      tone(BUZZER_PIN, 1800, 120);
      delay(170);
    }
    noTone(BUZZER_PIN);
  } else if (currentState == DEGRADED) {
    for (int i = 0; i < 2; i++) {
      tone(BUZZER_PIN, 1000, 180);
      delay(250);
    }
    noTone(BUZZER_PIN);
  }
}

void drawStatus(float temperature, float humidity) {
  if (!oledReady) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("FAULT-TOLERANT NODE");
  display.drawLine(0, 11, 127, 11, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(0, 16);
  if (currentState == ONLINE) display.print("ONLINE");
  else if (currentState == DEGRADED) display.print("DEGRADED");
  else display.print("OFFLINE");

  display.setTextSize(1);
  display.setCursor(0, 39);
  if (currentState == OFFLINE) display.println("LOGGING OFFLINE");
  else if (currentState == DEGRADED) display.println("MQTT unavailable");
  else display.println("Cloud sync active");

  display.setCursor(0, 51);
  display.printf("T:%.1fC H:%.0f%% Q:%u",
                 isnan(temperature) ? 0 : temperature,
                 isnan(humidity) ? 0 : humidity,
                 (unsigned)queuedRecords());
  display.display();
}

void scanButtons() {
  if (millis() - lastButtonScan < 35) return;
  lastButtonScan = millis();

  bool w = digitalRead(BTN_WIFI);
  bool m = digitalRead(BTN_MQTT);
  bool c = digitalRead(BTN_CLEAR);

  if (prevWiFiButton == HIGH && w == LOW) {
    simulateWiFiFailure = !simulateWiFiFailure;
    Serial.printf("[DEMO] Simulated Wi-Fi failure: %s\n", simulateWiFiFailure ? "ON" : "OFF");
    if (simulateWiFiFailure) WiFi.disconnect(true);
    else { WiFi.mode(WIFI_STA); WiFi.begin(WIFI_SSID, WIFI_PASSWORD); nextWiFiAttempt = millis() + 1000; }
  }
  if (prevMQTTButton == HIGH && m == LOW) {
    simulateMQTTFailure = !simulateMQTTFailure;
    Serial.printf("[DEMO] Simulated MQTT failure: %s\n", simulateMQTTFailure ? "ON" : "OFF");
    if (simulateMQTTFailure) mqtt.disconnect();
    else nextMQTTAttempt = millis() + 1000;
  }
  if (prevClearButton == HIGH && c == LOW) {
    simulateWiFiFailure = false;
    simulateMQTTFailure = false;
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    nextWiFiAttempt = millis() + 1000;
    nextMQTTAttempt = millis() + 1000;
    Serial.println("[DEMO] Faults cleared; reconnecting");
  }
  prevWiFiButton = w;
  prevMQTTButton = m;
  prevClearButton = c;
}

void maintainWiFi() {
  if (simulateWiFiFailure) return;
  if (WiFi.status() == WL_CONNECTED) {
    wifiBackoff = WIFI_RETRY_BASE_MS;
    return;
  }
  if (millis() >= nextWiFiAttempt) {
    Serial.println("[WiFi] Reconnection attempt...");
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    nextWiFiAttempt = millis() + wifiBackoff;
    wifiBackoff = min(wifiBackoff * 2, MAX_BACKOFF_MS);
  }
}

void maintainMQTT() {
  if (simulateWiFiFailure || WiFi.status() != WL_CONNECTED || simulateMQTTFailure) return;
  if (mqtt.connected()) {
    mqttBackoff = MQTT_RETRY_BASE_MS;
    return;
  }
  if (millis() >= nextMQTTAttempt) {
    Serial.println("[MQTT] Reconnection attempt...");
    String clientId = "Wokwi-ESP32-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    if (mqtt.connect(clientId.c_str())) {
      Serial.println("[MQTT] Connected");
      publishAndRemoveQueuedRecords();
      mqttBackoff = MQTT_RETRY_BASE_MS;
    } else {
      Serial.printf("[MQTT] Failed, state=%d\n", mqtt.state());
      nextMQTTAttempt = millis() + mqttBackoff;
      mqttBackoff = min(mqttBackoff * 2, MAX_BACKOFF_MS);
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(LED_ONLINE, OUTPUT);
  pinMode(LED_DEGRADED, OUTPUT);
  pinMode(LED_OFFLINE, OUTPUT);
  pinMode(BTN_WIFI, INPUT_PULLUP);
  pinMode(BTN_MQTT, INPUT_PULLUP);
  pinMode(BTN_CLEAR, INPUT_PULLUP);

  Wire.begin(21, 22);
  oledReady = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (oledReady) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("Starting fault-tolerant node...");
    display.display();
  }

  dht.begin();
  spiffsReady = SPIFFS.begin(true);
  Serial.printf("[SPIFFS] %s\n", spiffsReady ? "Ready" : "Unavailable");

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  nextWiFiAttempt = millis() + WIFI_RETRY_BASE_MS;

  Serial.println("\n=== ESP32 OFFLINE DETECTION DEMO ===");
  Serial.println("BTN_WIFI=GPIO32 | BTN_MQTT=GPIO33 | BTN_CLEAR=GPIO25");
}

void loop() {
  scanButtons();
  maintainWiFi();
  maintainMQTT();

  if (mqtt.connected() && !simulateMQTTFailure) {
    mqtt.loop();
    publishAndRemoveQueuedRecords();
  }

  updateState();
  soundAlert();

  if (millis() - lastSample >= SAMPLE_INTERVAL_MS) {
    lastSample = millis();
    float temperature = dht.readTemperature();
    float humidity = dht.readHumidity();

    if (isnan(temperature) || isnan(humidity)) {
      Serial.println("[SENSOR] DHT22 read failed");
      temperature = 0;
      humidity = 0;
    }

    String record = makeRecord(temperature, humidity);
    Serial.println("[SENSOR] " + record);
    publishLiveRecord(record);
    drawStatus(temperature, humidity);
  }

  delay(5); 
}