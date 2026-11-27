# Wi-Fi va API thoi tiet

Mo `wifi_weather.ino` trong Arduino IDE, chon ESP32, cai ArduinoJson (ban 7) trong Library Manager. Sua `WIFI_SSID`, `WIFI_PASSWORD`, `LATITUDE`, `LONGITUDE`, roi mo Serial Monitor 115200 baud. Sketch goi Open-Meteo moi 30 phut, in xac suat mua cao nhat va tong luong mua du bao trong 6 gio. Can Wi-Fi co Internet. Khong commit mat khau Wi-Fi that len GitHub.

Ket noi HTTPS hien dung `setInsecure()` de thu nghiem, chua xac thuc chung chi may chu. Truoc khi trien khai lau dai, nen cau hinh CA certificate hop le.
