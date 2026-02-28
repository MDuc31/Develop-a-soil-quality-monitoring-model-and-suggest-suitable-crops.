#include <SoftwareSerial.h>

/* =========================
 *  RS-485 BUS CHO CẢM BIẾN
 * ========================= */

// ----- Bus #1: NPK (Modbus 0x001E..0x0020) -----
#define RE1 6
#define DE1 9
SoftwareSerial rs1(4, 5);   // RX=D2 (RO1), TX=D3 (DI1)
const uint8_t  ID_NPK  = 1;  // vì tách bus nên có thể để 1

// ----- Bus #2: SEN0602 (Hum, Temp, EC, pH: 0x0000..0x0003) -----
#define RE2 10
#define DE2 10
SoftwareSerial rs2(7, 8);   // RX=D4 (RO2), TX=D5 (DI2)
const uint8_t  ID_SEN  = 1;  // mặc định 1 (không chung bus nên OK)

const uint32_t RS_BAUD = 9600;

/* =========================
 *  UART SANG ESP32 (CSV)
 * ========================= */
// Nano TX -> ESP32 RX2(GPIO16) (qua chia áp 5V->3V3)
#define ESP_RX_PIN 2   // (tuỳ chọn) Nano RX nếu cần nhận lại từ ESP32 (TX2=GPIO17)
#define ESP_TX_PIN 3   // Nano TX gửi sang ESP32 RX2 (GPIO16)
SoftwareSerial esp(ESP_RX_PIN, ESP_TX_PIN); // RX, TX

/* =========================
 *  CRC16 Modbus
 * ========================= */
uint16_t crc16(const uint8_t* buf, uint8_t len) {
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= buf[i];
    for (uint8_t j = 0; j < 8; j++) {
      if (crc & 1) crc = (crc >> 1) ^ 0xA001;
      else         crc >>= 1;
    }
  }
  return crc;
}

/* =========================
 *  Hàm đọc RTU dùng chung
 * ========================= */
bool modbusReadRegs(SoftwareSerial &ser, uint8_t RE, uint8_t DE,
                    uint8_t id, uint16_t startReg, uint16_t qty,
                    uint8_t *rx, uint8_t &rxLen, uint16_t minLenExpected,
                    uint16_t timeoutMs = 400)
{
  // Build request: id 03 startHi startLo qtyHi qtyLo CRCl CRCh
  uint8_t req[8] = { id, 0x03, (uint8_t)(startReg >> 8), (uint8_t)startReg,
                     (uint8_t)(qty >> 8), (uint8_t)qty, 0x00, 0x00 };
  uint16_t c = crc16(req, 6); req[6] = c & 0xFF; req[7] = c >> 8;

  ser.listen();                        // rất quan trọng khi có 2 SoftwareSerial
  while (ser.available()) ser.read();  // clear buffer cũ

  // TX
  digitalWrite(DE, HIGH); digitalWrite(RE, HIGH);
  delayMicroseconds(80);
  ser.write(req, 8);
  ser.flush();

  // RX
  digitalWrite(DE, LOW); digitalWrite(RE, LOW);

  // Read tối thiểu minLenExpected
  rxLen = 0; unsigned long t0 = millis();
  while ((millis() - t0) < timeoutMs) {
    if (ser.available() && rxLen < 64) rx[rxLen++] = (uint8_t)ser.read();
    if (rxLen >= minLenExpected) break;
  }
  if (rxLen < minLenExpected) return false;

  uint16_t crcRx = ((uint16_t)rx[rxLen - 1] << 8) | rx[rxLen - 2];
  if (crc16(rx, rxLen - 2) != crcRx) return false;
  if (rx[0] != id || rx[1] != 0x03)  return false;
  return true;
}

/* =========================
 *  NPK: 0x001E..0x0020 (3 regs)
 * ========================= */
bool readNPK(uint16_t &N, uint16_t &P, uint16_t &K) {
  uint8_t rx[32]; uint8_t n = 0;
  if (!modbusReadRegs(rs1, RE1, DE1, ID_NPK, 0x001E, 0x0003, rx, n, 11)) return false;
  if (rx[2] != 6) return false; // 3 regs => 6 data bytes
  N = ((uint16_t)rx[3] << 8) | rx[4];
  P = ((uint16_t)rx[5] << 8) | rx[6];
  K = ((uint16_t)rx[7] << 8) | rx[8];
  return true;
}

/* =========================
 *  SEN0602: 0x0000..0x0003 (4 regs: Hum, Temp, EC, pH)
 * ========================= */
bool readSEN0602(uint16_t &hum10, int16_t &temp10, uint16_t &ec, uint16_t &ph10) {
  uint8_t rx[32]; uint8_t n = 0;
  if (!modbusReadRegs(rs2, RE2, DE2, ID_SEN, 0x0000, 0x0004, rx, n, 13)) return false;
  if (rx[2] != 8) return false; // 4 regs => 8 data bytes
  hum10  = ((uint16_t)rx[3] << 8) | rx[4];
  temp10 = (int16_t)(((uint16_t)rx[5] << 8) | rx[6]); // signed
  ec     = ((uint16_t)rx[7] << 8) | rx[8];
  ph10   = ((uint16_t)rx[9] << 8) | rx[10];
  return true;
}

/* =========================
 *  SETUP
 * ========================= */
void setup() {
  Serial.begin(9600);

  pinMode(RE1, OUTPUT); pinMode(DE1, OUTPUT);
  pinMode(RE2, OUTPUT); pinMode(DE2, OUTPUT);
  digitalWrite(RE1, LOW); digitalWrite(DE1, LOW); // mặc định nhận
  digitalWrite(RE2, LOW); digitalWrite(DE2, LOW);

  rs1.begin(RS_BAUD);   // Bus 1: NPK
  rs2.begin(RS_BAUD);   // Bus 2: SEN0602

  esp.begin(9600);      // UART sang ESP32

  delay(500);
  Serial.println(F("Nano: NPK(bus1) + SEN0602(bus2) -> UART to ESP32 (CSV @9600)"));
}

/* =========================
 *  LOOP
 * ========================= */
void loop() {
  // Đọc NPK
  uint16_t N=0, P=0, K=0;
  bool okNPK = readNPK(N, P, K);

  // Đọc SEN0602
  uint16_t hum10=0, ec=0, ph10=0; 
  int16_t  temp10=0;
  bool okSEN = readSEN0602(hum10, temp10, ec, ph10);

  // Debug ra Serial PC
  if (okNPK) {
    Serial.print(F("NPK  | N=")); Serial.print(N);
    Serial.print(F(", P="));      Serial.print(P);
    Serial.print(F(", K="));      Serial.println(K);
  } else {
    Serial.println(F("NPK  | ⚠️ read fail (CRC/timeout)"));
  }

  if (okSEN) {
    Serial.print(F("SEN  | Hum="));  Serial.print(hum10/10.0f,1);
    Serial.print(F(" %RH, Temp="));  Serial.print(temp10/10.0f,1);
    Serial.print(F(" C, pH="));      Serial.print(ph10/10.0f,1);
    if (ec) { Serial.print(F(", EC(raw)=")); Serial.print(ec); }
    Serial.println();
  } else {
    Serial.println(F("SEN  | ⚠️ read fail (CRC/timeout)"));
  }

  // ===== GỬI CSV SANG ESP32 =====
  // Dòng dạng: N=...,P=...,K=...,H=...,T=...,pH=...\n
  // Nếu đọc fail, gửi -1 cho trường đó để ESP biết mất dữ liệu.
  esp.listen(); // chọn cổng esp trước khi gửi
  esp.print(F("N="));   esp.print(okNPK ? (int)N : -1);
  esp.print(F(",P="));  esp.print(okNPK ? (int)P : -1);
  esp.print(F(",K="));  esp.print(okNPK ? (int)K : -1);
  esp.print(F(",H="));  esp.print(okSEN ? (hum10/10.0f) : -1);
  esp.print(F(",T="));  esp.print(okSEN ? (temp10/10.0f) : -1);
  esp.print(F(",pH=")); esp.print(okSEN ? (ph10/10.0f) : -1);
  esp.print('\n');      // rất quan trọng để ESP32 đọc theo từng dòng

  delay(1000);
}
