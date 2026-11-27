# Loc nhieu tin hieu cam bien

Mo `filter_noise.ino` bang Arduino IDE, chon board ESP32 va Serial Monitor 115200 baud. Sketch doc cam bien do am dat o GPIO34 va anh sang o GPIO35 moi giay, xuat CSV gom gia tri tho va gia tri da loc.

Hai ngo vao analog de co nhieu: ba mau lien tiep lay trung vi (median) de bo dot bien don le, sau do EMA de lam muot dao dong nho. `SOIL_ALPHA = 0.20` va `LIGHT_ALPHA = 0.25`: giam alpha neu gia tri con rung, tang neu can phan ung nhanh hon. Gia tri loc van la ADC 0..4095, chua phai % do am hay lux; can hieu chuan cam bien rieng.

Khong can loc chan relay GPIO26: day la dau ra dieu khien, khong phai du lieu do. Neu sau nay dung gia tri de bat/tat bom, nen them nguong bat va nguong tat rieng (hysteresis) de tranh relay dong/ngat lien tuc. Nen kiem tra nguon, day noi va chan cam bien neu nhieu lon keo dai; bo loc phan mem khong sua duoc loi phan cung.
