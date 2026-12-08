// ESP32: gui du lieu tho cam bien qua MQTT va nhan lenh bom tu web (web/).
// Giao thuc: docs/mqtt-contract.md. Dat GPIO34, anh sang GPIO35, relay active-LOW GPIO26.
// Thu vien: PubSubClient (Nick O'Leary), ArduinoJson 7.
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

#define SOIL_PIN 34
#define LIGHT_PIN 35
#define RELAY_PIN 26

// Sua cho phu hop. KHONG commit mat khau that len GitHub.
const char* WIFI_SSID = "YOUR_WIFI";
const char* WIFI_PASSWORD = "YOUR_PASSWORD";
const char* MQTT_HOST = "broker.emqx.io"; // Broker cong cong: chi de thu nghiem
const uint16_t MQTT_PORT = 1883;
const char* MQTT_USER = "";
const char* MQTT_PASS = "";
const char* DEVICE_ID = "esp32-01";       // Phai trung Device ID trong web

const unsigned long SAMPLE_MS = 2000;
const unsigned long MIN_PUMP_MS = 500;
const unsigned long MAX_MANUAL_PUMP_MS = 15000;          // Gioi han cung moi lenh
const unsigned long MAX_PUMP_PER_DAY_MS = 5UL * 60UL * 1000UL; // Trung max_pump_per_day cua PAAPI
const unsigned long DAY_MS = 24UL * 60UL * 60UL * 1000UL;

WiFiClient net;
PubSubClient mqtt(net);
char topicRaw[64], topicStatus[64], topicCmd[64], topicAck[64];

bool pumpOn = false;
unsigned long pumpStart = 0, pumpDuration = 0;
unsigned long dayStart = 0, pumpTodayMs = 0;
unsigned long lastSample = 0, lastReconnect = 0;
uint32_t seq = 0;

int median3(int a, int b, int c) {
  if (a > b) { int t = a; a = b; b = t; }
  if (b > c) { int t = b; b = c; c = t; }
  if (a > b) { int t = a; a = b; b = t; }
  return b;
}

int readMedian(int pin) {
  int a = analogRead(pin); delay(5);
  int b = analogRead(pin); delay(5);
  int c = analogRead(pin);
  return median3(a, b, c);
}

void setPump(bool on, unsigned long now) {
  if (pumpOn && !on) pumpTodayMs += now - pumpStart; // Cong don thoi gian bom thuc te
  pumpOn = on;
  if (on) pumpStart = now;
  digitalWrite(RELAY_PIN, on ? LOW : HIGH); // Relay active-LOW
}

void publishRaw(unsigned long now) {
  char buf[200];
  unsigned long left = pumpOn ? pumpDuration - (now - pumpStart) : 0;
  snprintf(buf, sizeof buf,
           "{\"seq\":%lu,\"uptime_ms\":%lu,\"soil_raw\":%d,\"light_raw\":%d,\"pump\":%s,\"pump_left_ms\":%lu,\"rssi\":%d}",
           (unsigned long)++seq, now, readMedian(SOIL_PIN), readMedian(LIGHT_PIN),
           pumpOn ? "true" : "false", left, (int)WiFi.RSSI());
  mqtt.publish(topicRaw, buf);
}

void ack(const char* id, const char* cmd, bool ok, unsigned long durationMs, const char* msg) {
  JsonDocument doc;
  doc["id"] = id; doc["cmd"] = cmd; doc["ok"] = ok; doc["msg"] = msg;
  if (durationMs) doc["duration_ms"] = durationMs;
  char buf[200];
  serializeJson(doc, buf, sizeof buf);
  mqtt.publish(topicAck, buf);
}

void onMessage(char* topic, byte* payload, unsigned int len) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, len)) { ack("", "", false, 0, "bad json"); return; }
  const char* id = doc["id"] | "";
  const char* cmd = doc["cmd"] | "";
  unsigned long now = millis();

  if (strcmp(cmd, "pump_on") == 0) {
    unsigned long d = doc["duration_ms"] | 0UL;
    if (d < MIN_PUMP_MS) d = MIN_PUMP_MS;
    if (d > MAX_MANUAL_PUMP_MS) d = MAX_MANUAL_PUMP_MS;
    unsigned long used = pumpTodayMs + (pumpOn ? now - pumpStart : 0);
    if (used >= MAX_PUMP_PER_DAY_MS) { ack(id, cmd, false, 0, "daily limit"); return; }
    if (d > MAX_PUMP_PER_DAY_MS - used) d = MAX_PUMP_PER_DAY_MS - used;
    if (pumpOn) setPump(false, now); // Chot thoi gian nhip cu truoc khi bat nhip moi
    pumpDuration = d;
    setPump(true, now);
    ack(id, cmd, true, d, "pump on");
  } else if (strcmp(cmd, "pump_off") == 0) {
    setPump(false, now);
    ack(id, cmd, true, 0, "pump off");
  } else if (strcmp(cmd, "ping") == 0) {
    ack(id, cmd, true, 0, "pong");
  } else {
    ack(id, cmd, false, 0, "unknown cmd");
  }
  publishRaw(now); // Bao trang thai bom moi ngay lap tuc
}

void ensureConnected(unsigned long now) {
  if (WiFi.status() != WL_CONNECTED) {
    if (now - lastReconnect < 5000) return;
    lastReconnect = now;
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    return;
  }
  if (mqtt.connected() || now - lastReconnect < 3000) return;
  lastReconnect = now;
  String clientId = String("paapi-") + DEVICE_ID + "-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  // LWT: broker tu dang "offline" (retained) khi thiet bi mat ket noi
  if (mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS, topicStatus, 1, true, "offline")) {
    mqtt.publish(topicStatus, "online", true);
    mqtt.subscribe(topicCmd, 1);
    Serial.println("MQTT connected");
  } else {
    Serial.printf("MQTT failed, rc=%d\n", mqtt.state());
  }
}

void setup() {
  digitalWrite(RELAY_PIN, HIGH); // Tat relay truoc khi cau hinh output
  pinMode(RELAY_PIN, OUTPUT);
  Serial.begin(115200);
  analogReadResolution(12);
  snprintf(topicRaw, sizeof topicRaw, "paapi/%s/raw", DEVICE_ID);
  snprintf(topicStatus, sizeof topicStatus, "paapi/%s/status", DEVICE_ID);
  snprintf(topicCmd, sizeof topicCmd, "paapi/%s/cmd", DEVICE_ID);
  snprintf(topicAck, sizeof topicAck, "paapi/%s/ack", DEVICE_ID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);
  mqtt.setCallback(onMessage);
}

void loop() {
  unsigned long now = millis();
  // An toan: tat bom theo dong ho cua thiet bi, KHONG phu thuoc mang hay web
  if (pumpOn && now - pumpStart >= pumpDuration) {
    setPump(false, now);
    if (mqtt.connected()) publishRaw(now);
  }
  if (now - dayStart >= DAY_MS) { dayStart = now; pumpTodayMs = 0; }

  ensureConnected(now);
  mqtt.loop();

  if (mqtt.connected() && now - lastSample >= SAMPLE_MS) {
    lastSample = now;
    publishRaw(now);
  }
}
