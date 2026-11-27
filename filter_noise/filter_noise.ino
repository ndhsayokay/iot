// ESP32: soil sensor AOUT -> GPIO34, light sensor AO -> GPIO35.
// Keep this sketch separate from read_data_raw to compare raw/filtered readings.
#define SOIL_PIN 34
#define LIGHT_PIN 35

const float SOIL_ALPHA = 0.20f;
const float LIGHT_ALPHA = 0.25f;
const unsigned long SAMPLE_INTERVAL_MS = 1000;

float soilFiltered = 0;
float lightFiltered = 0;
bool initialized = false;
unsigned long lastSample = 0;

int median3(int a, int b, int c) {
  if (a > b) { int t = a; a = b; b = t; }
  if (b > c) { int t = b; b = c; c = t; }
  if (a > b) { int t = a; a = b; b = t; }
  return b;
}

int readMedian(int pin, int &raw) {
  int a = analogRead(pin);
  delay(5);
  int b = analogRead(pin);
  delay(5);
  int c = analogRead(pin);
  raw = c;
  return median3(a, b, c);
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12); // ESP32: 0..4095
  Serial.println("soil_raw,soil_filtered,light_raw,light_filtered");
}

void loop() {
  if (millis() - lastSample < SAMPLE_INTERVAL_MS) return;
  lastSample = millis();

  int soilRaw, lightRaw;
  int soilMedian = readMedian(SOIL_PIN, soilRaw);
  int lightMedian = readMedian(LIGHT_PIN, lightRaw);

  if (!initialized) {
    soilFiltered = soilMedian;
    lightFiltered = lightMedian;
    initialized = true;
  } else {
    soilFiltered += SOIL_ALPHA * (soilMedian - soilFiltered);
    lightFiltered += LIGHT_ALPHA * (lightMedian - lightFiltered);
  }

  Serial.print(soilRaw);
  Serial.print(',');
  Serial.print(soilFiltered, 1);
  Serial.print(',');
  Serial.print(lightRaw);
  Serial.print(',');
  Serial.println(lightFiltered, 1);
}
