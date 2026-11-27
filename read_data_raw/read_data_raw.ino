#define SOIL_PIN 34   // Chân AOUT cảm biến độ ẩm đất
#define LIGHT_PIN 35  // Chân AO cảm biến ánh sáng
#define RELAY_PIN 26  // Chân IN điều khiển Relay máy bơm

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH); // Tắt relay mặc định (với relay kích mức thấp)
  Serial.println("--- BAT DAU KIEM TRA CAM BIEN ---");
}

void loop() {
  int soilValue = analogRead(SOIL_PIN);
  int lightValue = analogRead(LIGHT_PIN);

  Serial.print("Do am dat (Tho): ");
  Serial.print(soilValue);
  Serial.print("  |  Anh sang (Tho): ");
  Serial.println(lightValue);

  delay(1000); // Đọc mỗi 1 giây
}
