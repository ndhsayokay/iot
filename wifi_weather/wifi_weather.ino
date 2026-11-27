#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h> // Install ArduinoJson in Library Manager

const char* WIFI_SSID = "Coffee later? inside";
const char* WIFI_PASSWORD = "khonggianyentinh";
const float LATITUDE = 10.8f;  // Replace with your garden coordinates
const float LONGITUDE = 106.7f;
const unsigned long UPDATE_MS = 30UL * 60UL * 1000UL;
const unsigned long RETRY_MS = 30UL * 1000UL;
unsigned long lastAttempt = 0;
bool firstAttempt = true;
bool lastSuccess = false;

bool fetchRainForecast(float &maxProbability, float &totalRainMm) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Connecting WiFi...");
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    unsigned long started = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - started < 10000) delay(100);
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("WiFi failed; status=%d (check SSID/password and 2.4 GHz network)\n", WiFi.status());
    return false;
  }
  Serial.print("WiFi connected; IP: ");
  Serial.println(WiFi.localIP());

  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") +
    String(LATITUDE, 5) + "&longitude=" + String(LONGITUDE, 5) +
    "&hourly=precipitation_probability,precipitation&forecast_hours=6&timezone=auto";
  WiFiClientSecure client;
  client.setInsecure(); // Prototype only: TLS certificate is not verified.
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(client, url)) {
    Serial.println("HTTP begin failed");
    return false;
  }
  int status = http.GET();
  if (status != 200) {
    Serial.printf("HTTP failed: %d (%s)\n", status, http.errorToString(status).c_str());
    if (status > 0) Serial.println(http.getString());
    http.end();
    return false;
  }

  JsonDocument doc;
  String payload = http.getString();
  http.end();
  DeserializationError error = deserializeJson(doc, payload);
  if (error) {
    Serial.printf("JSON parse failed: %s\n", error.c_str());
    Serial.printf("Response length: %u; first 160 chars: %s\n",
                  (unsigned)payload.length(), payload.substring(0, 160).c_str());
    return false;
  }
  JsonArray probabilities = doc["hourly"]["precipitation_probability"].as<JsonArray>();
  JsonArray rain = doc["hourly"]["precipitation"].as<JsonArray>();
  if (probabilities.isNull() || rain.isNull() || probabilities.size() == 0 || rain.size() == 0) {
    Serial.println("Forecast arrays missing or empty");
    return false;
  }
  maxProbability = 0;
  totalRainMm = 0;
  for (JsonVariant p : probabilities) {
    if (!p.isNull() && p.as<float>() > maxProbability) maxProbability = p.as<float>();
  }
  for (JsonVariant mm : rain) if (!mm.isNull()) totalRainMm += mm.as<float>();
  return true;
}

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
}

void loop() {
  if (!firstAttempt && millis() - lastAttempt < (lastSuccess ? UPDATE_MS : RETRY_MS)) return;
  firstAttempt = false;
  lastAttempt = millis();
  float probability, rainMm;
  lastSuccess = fetchRainForecast(probability, rainMm);
  if (lastSuccess) {
    Serial.printf("Rain next 6h: max probability %.0f%%, total %.1f mm\n", probability, rainMm);
  } else {
    Serial.println("Weather request failed; retry in 30 seconds");
  }
}
