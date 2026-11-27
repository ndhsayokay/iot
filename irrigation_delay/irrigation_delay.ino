#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h> // Install ArduinoJson in Library Manager

#define SOIL_PIN 34
#define LIGHT_PIN 35
#define RELAY_PIN 26

const char* WIFI_SSID = "Coffee later? inside";
const char* WIFI_PASSWORD = "khonggianyentinh";
const float LATITUDE = 10.8f; // Replace with garden coordinates
const float LONGITUDE = 106.7f;

// Calibrate these raw ADC thresholds for your own sensor. This example assumes
// larger ADC values mean drier soil; reverse comparisons if yours is opposite.
const float DRY_ON = 2800;
const float WET_OFF = 2200;
const float CRITICAL_DRY = 3500;
const float RAIN_PROBABILITY = 70;
const float RAIN_MM = 2.0f;
const unsigned long SAMPLE_MS = 1000;
const unsigned long WEATHER_MS = 30UL * 60UL * 1000UL;
const unsigned long DELAY_MS = 60UL * 60UL * 1000UL;
const unsigned long MAX_DELAY_MS = 3UL * 60UL * 60UL * 1000UL;
const unsigned long PUMP_MS = 10UL * 1000UL;
const unsigned long SOAK_MS = 5UL * 60UL * 1000UL;

enum State { IDLE, DELAYING, PUMPING, SOAKING };
State state = IDLE;
float soilFiltered = 0;
bool initialized = false;
bool weatherValid = false;
bool rainExpected = false;
unsigned long lastSample = 0, lastWeather = 0, stateSince = 0, delayStarted = 0;
bool firstWeather = true;

int median3(int a, int b, int c) {
  if (a > b) { int t = a; a = b; b = t; }
  if (b > c) { int t = b; b = c; c = t; }
  if (a > b) { int t = a; a = b; b = t; }
  return b;
}

int readSoil() {
  int a = analogRead(SOIL_PIN); delay(5);
  int b = analogRead(SOIL_PIN); delay(5);
  int c = analogRead(SOIL_PIN);
  return median3(a, b, c);
}

bool fetchWeather(bool &expectRain) {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    unsigned long started = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - started < 10000) delay(100);
  }
  if (WiFi.status() != WL_CONNECTED) return false;
  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") +
    String(LATITUDE, 5) + "&longitude=" + String(LONGITUDE, 5) +
    "&hourly=precipitation_probability,precipitation&forecast_hours=6&timezone=auto";
  WiFiClientSecure client;
  client.setInsecure(); // Prototype only: TLS certificate is not verified.
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  if (code != 200) { http.end(); return false; }
  JsonDocument doc;
  String payload = http.getString();
  http.end();
  DeserializationError error = deserializeJson(doc, payload);
  if (error) return false;
  JsonArray probabilities = doc["hourly"]["precipitation_probability"].as<JsonArray>();
  JsonArray rain = doc["hourly"]["precipitation"].as<JsonArray>();
  if (probabilities.isNull() || rain.isNull() || probabilities.size() == 0 || rain.size() == 0) return false;
  float maxProbability = 0, totalMm = 0;
  for (JsonVariant p : probabilities)
    if (!p.isNull() && p.as<float>() > maxProbability) maxProbability = p.as<float>();
  for (JsonVariant mm : rain) if (!mm.isNull()) totalMm += mm.as<float>();
  expectRain = maxProbability >= RAIN_PROBABILITY && totalMm >= RAIN_MM;
  Serial.printf("Forecast: %.0f%%, %.1f mm, delay=%s\n", maxProbability, totalMm, expectRain ? "yes" : "no");
  return true;
}

void enterState(State next, unsigned long now) {
  state = next;
  stateSince = now;
  digitalWrite(RELAY_PIN, next == PUMPING ? LOW : HIGH); // Active-low relay
  Serial.printf("State: %d\n", (int)next);
}

void setup() {
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);
  Serial.begin(115200);
  analogReadResolution(12);
  WiFi.mode(WIFI_STA);
}

void loop() {
  unsigned long now = millis();
  if (firstWeather || now - lastWeather >= WEATHER_MS) {
    firstWeather = false;
    lastWeather = now;
    weatherValid = fetchWeather(rainExpected);
    if (!weatherValid) Serial.println("Weather unavailable: use soil sensor");
  }
  now = millis();
  if (now - lastSample < SAMPLE_MS) return;
  lastSample = now;
  int soil = readSoil();
  soilFiltered = initialized ? soilFiltered + 0.20f * (soil - soilFiltered) : soil;
  initialized = true;
  int light = analogRead(LIGHT_PIN); // For logging; not used in irrigation decision.
  Serial.printf("Soil: %d / %.1f, light: %d, state: %d\n", soil, soilFiltered, light, (int)state);

  if (state == PUMPING) {
    if (now - stateSince >= PUMP_MS) enterState(SOAKING, now);
  } else if (state == SOAKING) {
    if (now - stateSince >= SOAK_MS) enterState(IDLE, now);
  } else if (soilFiltered <= WET_OFF) {
    if (state == DELAYING) enterState(IDLE, now);
  } else if (state == IDLE && soilFiltered >= DRY_ON) {
    if (soilFiltered < CRITICAL_DRY && weatherValid && rainExpected) {
      delayStarted = now;
      enterState(DELAYING, now);
    } else enterState(PUMPING, now);
  } else if (state == DELAYING) {
    if (soilFiltered >= CRITICAL_DRY || !weatherValid || !rainExpected ||
        now - delayStarted >= MAX_DELAY_MS) enterState(PUMPING, now);
    else if (now - stateSince >= DELAY_MS) enterState(DELAYING, now);
  }
}
