# Tuoi va hoan tuoi

Sketch `irrigation_delay.ino` la ban tich hop: cam bien dat GPIO34, anh sang GPIO35 (chi ghi log), relay kich muc LOW GPIO26. Can ESP32, thu vien ArduinoJson 7, Wi-Fi va toa do vuon. Sua cac thong so o dau file; khong commit mat khau that.

Gia dinh ADC dat **tang khi kho**. Do gia tri khi dat kho va khi dat uot truoc khi sua `DRY_ON`, `WET_OFF`, `CRITICAL_DRY`. Neu cam bien cua ban cho ADC giam khi kho, phai dao cac phep so sanh trong sketch truoc khi noi bom. Khong dung nguong mac dinh de chay bom that khi chua hieu chuan.

Moi giay: median 3 mau va EMA loc nhieu do am dat. Neu dat kho, API du bao mua >=70% va tong mua >=2 mm trong 6 gio thi hoan tuoi; kiem tra lai moi gio, toi da 3 gio. Dat qua kho, het han hoan, khong co du bao hoac du bao khong con mua thi tuoi. Moi luot bom toi da 10 giay, sau do cho 5 phut de nuoc ngam truoc khi do lai. Relay tat khi khoi dong; code gia dinh relay active-low. Kiem tra relay va nguon bom truoc khi thu.

API du bao co the sai, dac biet voi mua cuc bo. `setInsecure()` chi phu hop thu nghiem; khi trien khai can xac thuc TLS. Giai thich API: https://open-meteo.com/en/docs
