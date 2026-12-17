// Experiment 04 — CC1101 in receive mode on 433.92 MHz: live RSSI meter
//
// Receive only. The chip is tuned to 433.92 MHz, put into RX, and the RSSI register
// (received signal strength) is sampled as fast as SPI allows. Every 200 ms one line is
// printed: min / average / max level in dBm over that window, plus a bar for the max.
// A short burst from a remote shows up in "max" even if it lasts only a few ms.
//
// Wiring: same as experiment 03 (E07-M1101D): CSn=GPIO10, MOSI=GPIO11, SCK=GPIO12,
// MISO=GPIO13, VCC=3V3, GND=GND. Antenna attached.
// Register values: TI CC1101 datasheet (SWRS061); FSCTRL1/TEST*/FREND1 are the values
// TI SmartRF Studio recommends for 433 MHz with a narrow (<325 kHz) RX filter.

#include <SPI.h>

const int PIN_CS = 10, PIN_MOSI = 11, PIN_SCK = 12, PIN_MISO = 13;
SPISettings cc1101Spi(1000000, MSBFIRST, SPI_MODE0);

const double XOSC_HZ = 26e6;         // E07-M1101D crystal (EBYTE datasheet: 26 MHz)
const double FREQ_HZ = 433.92e6;     // carrier to listen on
const int RSSI_OFFSET_DB = 74;       // datasheet table for 433 MHz
const uint32_t WINDOW_MS = 200;

// --- low-level SPI (same idea as experiment 03) -------------------------------
int soLevel() { return gpio_get_level((gpio_num_t)PIN_MISO); }

bool select() {
  digitalWrite(PIN_CS, LOW);
  uint32_t t0 = micros();
  while (soLevel()) {
    if (micros() - t0 > 10000) { digitalWrite(PIN_CS, HIGH); return false; }
  }
  return true;
}
void deselect() { digitalWrite(PIN_CS, HIGH); }

uint8_t strobe(uint8_t cmd) {
  SPI.beginTransaction(cc1101Spi);
  select();
  uint8_t status = SPI.transfer(cmd);
  deselect();
  SPI.endTransaction();
  return status;
}

void writeReg(uint8_t addr, uint8_t value) {
  SPI.beginTransaction(cc1101Spi);
  select();
  SPI.transfer(addr);
  SPI.transfer(value);
  deselect();
  SPI.endTransaction();
}

uint8_t readRaw(uint8_t header) {
  SPI.beginTransaction(cc1101Spi);
  select();
  SPI.transfer(header);
  uint8_t v = SPI.transfer(0);
  deselect();
  SPI.endTransaction();
  return v;
}
uint8_t readReg(uint8_t addr) { return readRaw(0x80 | addr); }

// Status registers (0x30..0x3D) change while the radio runs; the datasheet errata warns a
// single read can catch a value mid-update. Read until two consecutive reads agree.
uint8_t readStatus(uint8_t addr) {
  uint8_t a = readRaw(0xC0 | addr), b;
  while ((b = readRaw(0xC0 | addr)) != a) a = b;
  return a;
}

// --- CC1101 registers / strobes used here --------------------------------------
enum : uint8_t {
  FSCTRL1 = 0x0B, FREQ2 = 0x0D, FREQ1 = 0x0E, FREQ0 = 0x0F, MDMCFG4 = 0x10,
  MCSM0 = 0x18, FREND1 = 0x21, TEST2 = 0x2C, TEST1 = 0x2D, TEST0 = 0x2E,
  SRES = 0x30, SRX = 0x34, SIDLE = 0x36,
  RSSI = 0x34, MARCSTATE = 0x35,
};

bool resetChip() {
  digitalWrite(PIN_CS, LOW);  delayMicroseconds(10);
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(45);
  SPI.beginTransaction(cc1101Spi);
  if (!select()) { SPI.endTransaction(); return false; }
  SPI.transfer(SRES);
  uint32_t t0 = micros();
  while (soLevel()) { if (micros() - t0 > 10000) break; }
  deselect();
  SPI.endTransaction();
  return true;
}

// Frequency word: FREQ = f_carrier * 2^16 / f_xosc, split into 3 bytes.
uint32_t freqWord(double hz) { return (uint32_t)(hz * 65536.0 / XOSC_HZ + 0.5); }

void configureRx() {
  uint32_t fw = freqWord(FREQ_HZ);
  writeReg(FREQ2, (fw >> 16) & 0xFF);
  writeReg(FREQ1, (fw >> 8) & 0xFF);
  writeReg(FREQ0, fw & 0xFF);
  // RX filter bandwidth: BW = f_xosc / (8 * (4 + M) * 2^E). E=2, M=0 -> 203 kHz
  // (wide enough for cheap remotes whose frequency drifts). Low nibble = data rate exp, keep default.
  writeReg(MDMCFG4, 0x8C);
  writeReg(MCSM0, 0x18);    // FS_AUTOCAL=01: calibrate the synthesizer on every IDLE->RX
  writeReg(FSCTRL1, 0x06);  // IF frequency (SmartRF)
  writeReg(FREND1, 0x56);   // RX front-end currents (SmartRF)
  writeReg(TEST2, 0x81);    // datasheet: better sensitivity for RX BW < 325 kHz
  writeReg(TEST1, 0x35);
  writeReg(TEST0, 0x0B);    // reset value: keeps VCO selection calibration on (see experiment 05)
}

int toDbm(uint8_t raw) {
  int v = raw >= 128 ? (int)raw - 256 : raw;  // 2's complement, 0.5 dB per step
  return v / 2 - RSSI_OFFSET_DB;
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n=== Experiment 04: CC1101 RSSI @ 433.92 MHz (RX only) ===");

  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  gpio_pullup_en((gpio_num_t)PIN_MISO);

  if (!resetChip()) { Serial.println("CC1101 does not answer - check wiring"); while (true) delay(1000); }
  Serial.printf("VERSION=0x%02X\n", readStatus(0x31));

  configureRx();
  uint32_t fw = freqWord(FREQ_HZ);
  Serial.printf("FREQ word 0x%06lX -> %.5f MHz (FREQ2/1/0 = %02X %02X %02X)\n", (unsigned long)fw,
                fw * XOSC_HZ / 65536.0 / 1e6, readReg(FREQ2), readReg(FREQ1), readReg(FREQ0));

  strobe(SRX);
  delay(5);
  uint8_t ms = readStatus(MARCSTATE) & 0x1F;
  Serial.printf("MARCSTATE=0x%02X %s\n", ms, ms == 0x0D ? "(RX - receiving)" : "(NOT in RX!)");
  Serial.println("\n  min   avg   max dBm   (bar = max, -110 .. -20 dBm)");
}

void loop() {
  int mn = 0, mx = -200;
  long sum = 0;
  int n = 0;
  uint32_t t0 = millis();
  while (millis() - t0 < WINDOW_MS) {
    int d = toDbm(readStatus(RSSI));
    if (d < mn) mn = d;
    if (d > mx) mx = d;
    sum += d;
    n++;
  }
  int avg = sum / n;

  char bar[46];
  int len = constrain((mx + 110) / 2, 0, 45);
  memset(bar, '#', len);
  bar[len] = 0;
  Serial.printf("%5d %5d %5d   |%-45s| %s\n", mn, avg, mx, bar, mx - avg > 15 ? "<- burst" : "");

  // Sanity: if the chip fell out of RX (e.g. RX FIFO overflow), put it back.
  uint8_t ms = readStatus(MARCSTATE) & 0x1F;
  if (ms != 0x0D) {
    strobe(SIDLE);
    strobe(0x3A);  // SFRX: flush RX FIFO
    strobe(SRX);
  }
}
