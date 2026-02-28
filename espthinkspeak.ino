// ==================== MODEM CONFIG ====================
#define TINY_GSM_MODEM_SIM7600   // A7680C dùng core SIM7600

#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <TinyGsmClient.h>
#include "ThingSpeak.h"

// --------- LCD 2004 (I2C 0x27) ----------
LiquidCrystal_I2C lcd(0x27, 20, 4);   // địa chỉ 0x27, 20 cột 4 hàng

// --------- UART2 nhận dữ liệu từ Arduino Nano ----------
HardwareSerial SerialESP(2); // UART2 cho NPK, T, H, pH

// --------- UART1 cho modem A7680C (SIM7600) ----------
#define MODEM_PWR_KEY   15
#define MODEM_TX        17   // ESP32 TX -> RX module
#define MODEM_RX        16   // ESP32 RX -> TX module
#define SerialMon       Serial

HardwareSerial SerialGsm(1);          // UART1
TinyGsm       modem(SerialGsm);       // TinyGSM modem
TinyGsmClient gsmClient(modem);       // client cho ThingSpeak

// --------- APN & ThingSpeak ----------
const char apn[]      = "v-internet";   // sửa theo mạng của bạn
const char gprsUser[] = "";
const char gprsPass[] = "";
const char simPIN[]   = "";           // nếu SIM có PIN thì điền, không thì để trống

unsigned long myChannelNumber =  3139445;     // <<< sửa thành Channel ID của bạn
const char * myWriteAPIKey    = "NSV034NG4CHJT0I4"; // <<< sửa thành Write API Key

// Gửi dữ liệu mỗi 20s
unsigned long lastTsUpdate = 0;
const unsigned long tsInterval = 20000;

// ==================== BIẾN DỮ LIỆU ====================

// Buffer đọc 1 dòng UART
String line;

// Giá trị đo (dùng chung cho LCD + ThingSpeak)
float gN  = -1;
float gP  = -1;
float gK  = -1;
float gH  = -1;
float gT  = -1;
float gPH = -1;

// ==================== HÀM PARSE CSV ====================
// Parse key=value trong chuỗi CSV: "N=..,P=..,K=..,H=..,T=..,pH=.."
bool parseLine(const String& s, const char* key, float& outVal) {
  String pat = String(key) + "=";
  int i = s.indexOf(pat);
  if (i < 0) return false;
  i += pat.length();
  int j = s.indexOf(',', i);
  if (j < 0) j = s.length();
  String num = s.substring(i, j);
  outVal = num.toFloat();
  return true;
}

// ==================== HÀM BẬT MODEM ====================
void powerOnModem() {
  pinMode(MODEM_PWR_KEY, OUTPUT);
  digitalWrite(MODEM_PWR_KEY, LOW);
  delay(1000);
  digitalWrite(MODEM_PWR_KEY, HIGH);
  // nhiều board A7680C tự bật khi có nguồn, đoạn này có hoặc không đều được
}

// ==================== KẾT NỐI MẠNG GPRS ====================
bool connectGPRS() {
  SerialMon.println("[MODEM] Khởi động modem...");
  if (!modem.restart()) {
    SerialMon.println("[MODEM] restart thất bại");
    return false;
  }

  if (String(simPIN).length()) {
    modem.simUnlock(simPIN);
  }

  SerialMon.println("[MODEM] Kết nối mạng...");
  if (!modem.waitForNetwork()) {
    SerialMon.println("[MODEM] Không tìm thấy mạng");
    return false;
  }

  SerialMon.println("[MODEM] Đăng ký GPRS...");
  if (!modem.gprsConnect(apn, gprsUser, gprsPass)) {
    SerialMon.println("[MODEM] GPRS connect thất bại");
    return false;
  }

  SerialMon.println("[MODEM] GPRS OK");
  return true;
}

// ==================== GỬI DỮ LIỆU LÊN THINGSPEAK ====================
void sendToThingSpeak() {
  // chỉ gửi nếu đã có dữ liệu hợp lệ (ví dụ N không phải -1)
  if (gN < 0 && gP < 0 && gK < 0 && gT < 0 && gH < 0 && gPH < 0) {
    SerialMon.println("[TS] Chưa có dữ liệu hợp lệ, bỏ qua");
    return;
  }

  // nếu mất GPRS thì thử kết nối lại
  if (!modem.isGprsConnected()) {
    SerialMon.println("[TS] GPRS mất, thử connect lại...");
    if (!connectGPRS()) {
      SerialMon.println("[TS] Không kết nối lại được GPRS");
      return;
    }
  }

  // set các field
  ThingSpeak.setField(1, gN);
  ThingSpeak.setField(2, gP);
  ThingSpeak.setField(3, gK);
  ThingSpeak.setField(4, gT);
  ThingSpeak.setField(5, gH);
  ThingSpeak.setField(6, gPH);

  int httpCode = ThingSpeak.writeFields(myChannelNumber, myWriteAPIKey);
  if (httpCode == 200) {
    SerialMon.println("[TS] Gửi dữ liệu thành công");
  } else {
    SerialMon.print("[TS] Lỗi HTTP, code = ");
    SerialMon.println(httpCode);
  }
}

// ==================== SETUP ====================
void setup() {
  SerialMon.begin(115200);
  delay(2000);

  // UART2: nhận dữ liệu từ Arduino Nano
  SerialESP.begin(9600, SERIAL_8N1, 33, 32); // RX=33, TX=32

  SerialMon.println("ESP32 UART2 RX ready (GPIO33<-Nano TX).");

  // I2C cho LCD
  Wire.begin(21, 22);           // SDA=21, SCL=22
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Waiting data...");

  // UART1 cho modem
  SerialGsm.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
  powerOnModem();

  // Kết nối GPRS
  if (!connectGPRS()) {
    SerialMon.println("[MODEM] Không kết nối được GPRS, vẫn tiếp tục loop để thử lại sau");
  }

  // Khởi tạo ThingSpeak với client GSM
  ThingSpeak.begin(gsmClient);
}

// ==================== LOOP ====================
void loop() {
  // --------- 1. Nhận dữ liệu từ Arduino Nano qua UART2 ---------
  while (SerialESP.available()) {
    char c = (char)SerialESP.read();
    if (c == '\r') continue;         // bỏ CR
    if (c == '\n') {
      // Có 1 dòng hoàn chỉnh → xử lý
      SerialMon.print("RX: ");
      SerialMon.println(line);

      // Parse nhanh: N=..,P=..,K=..,H=..,T=..,pH=..
      float N = -1, P = -1, K = -1, H = -1, T = -1, pH = -1;
      parseLine(line, "N",  N);
      parseLine(line, "P",  P);
      parseLine(line, "K",  K);
      parseLine(line, "H",  H);
      parseLine(line, "T",  T);
      parseLine(line, "pH", pH);

      // Lưu vào biến toàn cục để LCD + ThingSpeak dùng
      gN  = N;
      gP  = P;
      gK  = K;
      gH  = H;
      gT  = T;
      gPH = pH;

      // In debug
      SerialMon.printf("Parsed -> N=%.0f, P=%.0f, K=%.0f, H=%.1f, T=%.1f, pH=%.1f\n",
                       N, P, K, H, T, pH);

      // --------- 2. Hiển thị lên LCD 2004 ---------
      lcd.clear();

      // Dòng 1: N, P, K
      lcd.setCursor(0, 0);
      lcd.print("N:");
      lcd.print((int)N);
      lcd.print(" P:");
      lcd.print((int)P);
      lcd.print(" K:");
      lcd.print((int)K);

      // Dòng 2: T, H, pH
      lcd.setCursor(0, 1);
      lcd.print("T:");
      lcd.print(T, 1);
      lcd.print(" H:");
      lcd.print(H, 1);
      lcd.print(" pH:");
      lcd.print(pH, 1);

      line = ""; // clear cho lần sau
    } else {
      if (line.length() < 200) line += c;
      else line = ""; // quá dài thì reset
    }
  }

  // --------- 3. Gửi dữ liệu lên ThingSpeak theo chu kỳ ---------
  unsigned long now = millis();
  if (now - lastTsUpdate > tsInterval) {
    sendToThingSpeak();
    lastTsUpdate = now;
  }
}
