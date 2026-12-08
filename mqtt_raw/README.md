# Gui du lieu tho qua MQTT

Sketch `mqtt_raw.ino` (Arduino, ESP32) doc cam bien dat GPIO34 va anh sang GPIO35 (median 3 mau), moi 2 giay gui JSON tho len `paapi/<DEVICE_ID>/raw`, va nhan lenh bom tu web tai `paapi/<DEVICE_ID>/cmd`. Giao thuc day du: `docs/mqtt-contract.md`.

Cai thu vien PubSubClient va ArduinoJson 7 trong Library Manager. Sua `WIFI_SSID`, `WIFI_PASSWORD`, `MQTT_HOST`, `DEVICE_ID` o dau file (khong commit mat khau that). Web dung WebSocket (`wss://broker.emqx.io:8084/mqtt`), ESP32 dung TCP 1883 – cung mot broker nen van thay nhau.

An toan bom nam o thiet bi, khong phu thuoc web: moi lenh bi kep 0.5–15 s, tong bom thu cong toi da 5 phut/24 gio, bom tu tat theo `millis()` ke ca khi mat mang. Relay tat khi khoi dong; LWT bao `offline` khi mat ket noi.

Sketch nay chi la ban thu nghiem cho web. Firmware chinh thuc (ESP-IDF, C99, lop PAAPI tu dong tuoi) thuoc milestone 2–3. Broker cong cong ai cung gui lenh duoc: chi dung de thu, trien khai that can broker rieng co tai khoan va TLS.
