// Experiment 05 — CC1101 frequency scanner (RX only): text "waterfall" in Serial Monitor
//
// The radio is retuned step by step across a band; at every step it listens for a short
// "dwell" time and keeps the strongest RSSI seen. One sweep = one text line, so lines
// scrolling down form a waterfall: time goes down, frequency goes right.
//
// Bands (alternating, one line each):
//   433: 420.0 .. 450.0 MHz  — ISM 433 band (remotes, sensors, doorbells)
//   900: 880.0 .. 915.0 MHz  — mobile phone uplink GSM/LTE-900 (your phone during a call)
//
// Wiring: same as experiments 03/04 (E07-M1101D on GPIO10..13, 3V3, GND).

#include <SPI.h>

const int PIN_CS = 10, PIN_MOSI = 11, PIN_SCK = 12, PIN_MISO = 13;
SPISettings cc1101Spi(2000000, MSBFIRST, SPI_MODE0);
const double XOSC_HZ = 26e6;
const int RSSI_OFFSET_DB = 74;

struct Band {
  const char *name;
  double startMHz, stopMHz, stepMHz;
  uint16_t dwellUs;  // listening time per step
};
// 200 kHz step = RX filter width (203 kHz), so the steps cover the band without gaps.
// 900 MHz dwell 4.7 ms: a GSM phone transmits one 0.577 ms burst every 4.615 ms,
// so each step is guaranteed to overlap a burst if the phone is on that frequency.
const Band BANDS[] = {
  {"433", 420.0, 450.0, 0.2, 1500},
  {"900", 880.0, 915.0, 0.2, 4700},
  {"TWR", 920.0, 928.0, 0.2, 2000},  // tower downlink (GSM/LTE-900 starts at 925 MHz)
};
const int MAX_STEPS = 200;
int levels[MAX_STEPS];

// --- SPI helpers (as in experiments 03/04) --------------------------------------
int soLevel() { return gpio_get_level((gpio_num_t)PIN_MISO); }
bool select() {
  digitalWrite(PIN_CS, LOW);
  uint32_t t0 = micros();
  while (soLevel()) if (micros() - t0 > 10000) { digitalWrite(PIN_CS, HIGH); return false; }
  return true;
}
void deselect() { digitalWrite(PIN_CS, HIGH); }
void strobe(uint8_t c) { SPI.beginTransaction(cc1101Spi); select(); SPI.transfer(c); deselect(); SPI.endTransaction(); }
void writeReg(uint8_t a, uint8_t v) {
  SPI.beginTransaction(cc1101Spi); select(); SPI.transfer(a); SPI.transfer(v); deselect(); SPI.endTransaction();
}
uint8_t readRaw(uint8_t h) {
  SPI.beginTransaction(cc1101Spi); select(); SPI.transfer(h); uint8_t v = SPI.transfer(0); deselect(); SPI.endTransaction();
  return v;
}
uint8_t readStatus(uint8_t a) {
  uint8_t x = readRaw(0xC0 | a), y;
  while ((y = readRaw(0xC0 | a)) != x) x = y;
  return x;
}

enum : uint8_t {
  FSCTRL1 = 0x0B, FREQ2 = 0x0D, FREQ1 = 0x0E, FREQ0 = 0x0F, MDMCFG4 = 0x10, MCSM0 = 0x18,
  FSCAL1 = 0x25, FREND1 = 0x21, TEST2 = 0x2C, TEST1 = 0x2D, TEST0 = 0x2E,
  SRES = 0x30, SRX = 0x34, SIDLE = 0x36, RSSI = 0x34, MARCSTATE = 0x35,
};

bool resetChip() {
  digitalWrite(PIN_CS, LOW);  delayMicroseconds(10);
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(45);
  SPI.beginTransaction(cc1101Spi);
  if (!select()) { SPI.endTransaction(); return false; }
  SPI.transfer(SRES);
  uint32_t t0 = micros();
  while (soLevel() && micros() - t0 < 10000) {}
  deselect(); SPI.endTransaction();
  return true;
}

const uint16_t RSSI_PAUSE_US = 300;
int notInRx = 0, calFail = 0;  // diagnostics per sweep

int toDbm(uint8_t raw) { return (raw >= 128 ? (int)raw - 256 : raw) / 2 - RSSI_OFFSET_DB; }

// Retune and measure: IDLE -> new frequency -> RX (auto-calibration ~0.8 ms) -> listen.
int measure(double mhz, uint16_t dwellUs) {
  strobe(SIDLE);
  uint32_t fw = (uint32_t)(mhz * 1e6 * 65536.0 / XOSC_HZ + 0.5);
  writeReg(FREQ2, fw >> 16);
  writeReg(FREQ1, fw >> 8);
  writeReg(FREQ0, fw);
  strobe(SRX);
  uint32_t t0 = micros();
  while ((readStatus(MARCSTATE) & 0x1F) != 0x0D && micros() - t0 < 3000) {}
  if ((readStatus(MARCSTATE) & 0x1F) != 0x0D) notInRx++;
  if (readRaw(0x80 | FSCAL1) == 0x3F) calFail++;  // 0x3F = VCO could not be calibrated
  delayMicroseconds(250);  // let the AGC settle before trusting RSSI
  int best = -200;
  t0 = micros();
  // The SPI clock itself radiates: its odd harmonics land in the 433 band (with a 4 MHz clock
  // at 420, 428, 436 ... MHz) and our own antenna picks them up. So keep SPI quiet most of the
  // time: one short RSSI read, then a pause with no clock on the wires.
  while (micros() - t0 < dwellUs) {
    delayMicroseconds(RSSI_PAUSE_US);
    int d = toDbm(readStatus(RSSI));
    if (d > best) best = d;
  }
  return best;
}

// One character per column: level -100..-30 dBm in 7 dB steps.
char levelChar(int dbm) {
  static const char ramp[] = " .:-=+*#%@";
  int i = (dbm + 100) / 7;
  return ramp[constrain(i, 0, 9)];
}

const int COLS = 75;  // columns per band line; several steps are merged into one column (max)

void printAxis(const Band &b) {
  char line[COLS + 1];
  memset(line, ' ', COLS);
  line[COLS] = 0;
  Serial.printf("%s  %.0f", b.name, b.startMHz);
  int mid = COLS / 2;
  Serial.printf("%*s%.1f%*s%.0f MHz\n", mid - 8, "", (b.startMHz + b.stopMHz) / 2, mid - 10, "", b.stopMHz);
}

void sweep(const Band &b) {
  int steps = (int)((b.stopMHz - b.startMHz) / b.stepMHz + 0.5) + 1;
  steps = min(steps, MAX_STEPS);
  int peakI = 0;
  long sum = 0;
  notInRx = calFail = 0;
  for (int i = 0; i < steps; i++) {
    levels[i] = measure(b.startMHz + i * b.stepMHz, b.dwellUs);
    sum += levels[i];
    if (levels[i] > levels[peakI]) peakI = i;
  }
  char line[COLS + 1];
  for (int c = 0; c < COLS; c++) {
    int from = c * steps / COLS, to = max(from + 1, (c + 1) * steps / COLS);
    int m = -200;
    for (int i = from; i < to; i++) m = max(m, levels[i]);
    line[c] = levelChar(m);
  }
  line[COLS] = 0;
  Serial.printf("%s |%s| avg %4ld  peak %4d dBm @ %.1f MHz", b.name, line, sum / steps,
                levels[peakI], b.startMHz + peakI * b.stepMHz);
  if (notInRx || calFail) Serial.printf("  [notRX %d, calFail %d of %d]", notInRx, calFail, steps);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n=== Experiment 05: CC1101 scanner (RX only) ===");
  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  gpio_pullup_en((gpio_num_t)PIN_MISO);
  if (!resetChip()) { Serial.println("CC1101 does not answer"); while (true) delay(1000); }

  writeReg(MDMCFG4, 0x8C);  // RX filter 203 kHz
  writeReg(MCSM0, 0x18);    // auto-calibrate on IDLE->RX
  writeReg(FSCTRL1, 0x06);
  writeReg(FREND1, 0x56);
  writeReg(TEST2, 0x81);
  writeReg(TEST1, 0x35);
  // TEST0 = 0x0B (reset value): VCO_SEL_CAL_EN=1, the calibration also picks the right VCO
  // core for the frequency. 0x09 (SmartRF value for one fixed frequency) turns that stage off,
  // and calibration then fails (FSCAL1 = 0x3F) across most of a wide sweep.
  writeReg(TEST0, 0x0B);

  Serial.println("Legend: ' '<-100  .  :  -  =  +  *  #  %  @>=-37 dBm (7 dB per symbol)");
}

uint32_t lineNo = 0;
void loop() {
  if (lineNo % 20 == 0) {
    Serial.println();
    for (const Band &b : BANDS) printAxis(b);
  }
  for (const Band &b : BANDS) sweep(b);
  lineNo++;
}
