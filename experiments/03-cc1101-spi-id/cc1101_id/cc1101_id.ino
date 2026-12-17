// Experiment 03 — ESP32-S3 talks to CC1101 over SPI: reset, read chip ID, write/read test
//
// No radio functions yet: this only proves the wiring and the SPI protocol work.
// Register numbers and values are from the TI CC1101 datasheet (SWRS061).
//
// Wiring (ESP32-S3 DevKitC-1 GPIO -> CC1101 module pin):
//   GPIO10 -> CSn   (chip select, active LOW)
//   GPIO11 -> SI    (MOSI: ESP32 -> CC1101)
//   GPIO12 -> SCLK  (SPI clock)
//   GPIO13 <- SO    (MISO: CC1101 -> ESP32; also "chip ready" signal)
//   3V3    -> VCC   (3.3 V only!)
//   GND    -> GND
//   GDO0 / GDO2 are not used yet.

#include <SPI.h>

const int PIN_CS = 10;
const int PIN_MOSI = 11;
const int PIN_SCK = 12;
const int PIN_MISO = 13;

// Slow clock on purpose: easy to see in PulseView. CC1101 accepts up to 10 MHz.
const uint32_t SPI_HZ = 500000;
SPISettings cc1101Spi(SPI_HZ, MSBFIRST, SPI_MODE0);

// Header byte: bit7 = read(1)/write(0), bit6 = burst, bits5..0 = address.
const uint8_t READ_SINGLE = 0x80;
const uint8_t READ_BURST = 0xC0;

// Registers
const uint8_t REG_IOCFG2 = 0x00;    // reset value 0x29
const uint8_t REG_ADDR = 0x09;      // device address filter, reset 0x00 — harmless to write
const uint8_t REG_FREQ2 = 0x0D;     // reset value 0x1E
const uint8_t STROBE_SRES = 0x30;   // command strobe: reset chip
// Status registers 0x30..0x3D share addresses with strobes; they are read only
// with the burst bit set, otherwise the chip executes the strobe instead.
const uint8_t STATUS_PARTNUM = 0x30;
const uint8_t STATUS_VERSION = 0x31;
const uint8_t STATUS_MARCSTATE = 0x35;

uint8_t lastStatus = 0;  // chip status byte returned while the header byte is sent

// Level of the SO/MISO line. Arduino digitalRead() returns 0 for a pin owned by SPI
// (it only reads pins registered as GPIO), so read the pad directly through ESP-IDF.
int soLevel() { return gpio_get_level((gpio_num_t)PIN_MISO); }

// Pull CSn low and wait until the chip pulls SO low = its crystal oscillator runs
// and it is ready for SPI. Returns false if it never happens (wiring/power issue).
bool select() {
  digitalWrite(PIN_CS, LOW);
  uint32_t t0 = micros();
  while (soLevel() == HIGH) {
    if (micros() - t0 > 10000) {
      digitalWrite(PIN_CS, HIGH);
      return false;
    }
  }
  return true;
}

void deselect() { digitalWrite(PIN_CS, HIGH); }

bool strobe(uint8_t cmd) {
  SPI.beginTransaction(cc1101Spi);
  bool ok = select();
  if (ok) lastStatus = SPI.transfer(cmd);
  deselect();
  SPI.endTransaction();
  return ok;
}

int readReg(uint8_t header) {
  SPI.beginTransaction(cc1101Spi);
  if (!select()) { SPI.endTransaction(); return -1; }
  lastStatus = SPI.transfer(header);  // 1st byte out: header, in: status
  uint8_t v = SPI.transfer(0x00);     // 2nd byte out: dummy, in: register value
  deselect();
  SPI.endTransaction();
  return v;
}

bool writeReg(uint8_t addr, uint8_t value) {
  SPI.beginTransaction(cc1101Spi);
  if (!select()) { SPI.endTransaction(); return false; }
  lastStatus = SPI.transfer(addr);  // bit7 = 0 -> write
  SPI.transfer(value);
  deselect();
  SPI.endTransaction();
  return true;
}

// Manual reset sequence from the datasheet (section "Power-On Start-Up Sequence"):
// toggle CSn, keep it high > 40 us, then send SRES and wait for SO to go low again.
bool resetChip() {
  digitalWrite(PIN_CS, HIGH);
  delayMicroseconds(5);
  digitalWrite(PIN_CS, LOW);
  delayMicroseconds(10);
  digitalWrite(PIN_CS, HIGH);
  delayMicroseconds(45);

  SPI.beginTransaction(cc1101Spi);
  if (!select()) { SPI.endTransaction(); return false; }
  SPI.transfer(STROBE_SRES);
  // SO stays high while the chip resets; it goes low when the reset is done.
  uint32_t t0 = micros();
  while (soLevel() == HIGH) {
    if (micros() - t0 > 10000) { deselect(); SPI.endTransaction(); return false; }
  }
  deselect();
  SPI.endTransaction();
  return true;
}

const char *stateName(uint8_t status) {
  static const char *names[] = {"IDLE", "RX", "TX", "FSTXON", "CALIBRATE", "SETTLING",
                                "RXFIFO_OVERFLOW", "TXFIFO_UNDERFLOW"};
  return names[(status >> 4) & 0x07];
}

void printReg(const char *name, int v, int expected) {
  Serial.printf("  %-10s = ", name);
  if (v < 0) { Serial.println("NO RESPONSE (SO never went low)"); return; }
  Serial.printf("0x%02X", v);
  if (expected >= 0) Serial.printf("  (expected 0x%02X) %s", expected, v == expected ? "OK" : "MISMATCH");
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n=== Experiment 03: CC1101 SPI ID ===");

  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);

  // Line check before SPI takes the pins. With CSn HIGH the CC1101 leaves SO floating,
  // so SO must follow our internal pull-up/pull-down. With CSn LOW a powered chip drives SO.
  auto probe = [](int pin, int mode) { pinMode(pin, mode); delay(2); return digitalRead(pin); };
  int soUpCsHigh = probe(PIN_MISO, INPUT_PULLUP);
  int soDnCsHigh = probe(PIN_MISO, INPUT_PULLDOWN);
  digitalWrite(PIN_CS, LOW);
  int soUpCsLow = probe(PIN_MISO, INPUT_PULLUP);
  int soDnCsLow = probe(PIN_MISO, INPUT_PULLDOWN);
  digitalWrite(PIN_CS, HIGH);
  Serial.printf("Line check SO(GPIO13): CS=1 pullup->%d pulldown->%d | CS=0 pullup->%d pulldown->%d\n",
                soUpCsHigh, soDnCsHigh, soUpCsLow, soDnCsLow);
  if (soUpCsHigh == 0 && soDnCsHigh == 0)
    Serial.println("  SO is held LOW even with CS=1: CC1101 unpowered, or SO shorted to GND");
  else if (soUpCsHigh == 1 && soDnCsHigh == 0 && soUpCsLow == 1 && soDnCsLow == 0)
    Serial.println("  SO floats in both cases: SO or CSn not connected, or CC1101 unpowered");
  else if (soUpCsHigh == 1 && soDnCsHigh == 0 && soUpCsLow == 0 && soDnCsLow == 0)
    Serial.println("  SO floats with CS=1 and is driven LOW with CS=0: CC1101 answers, wiring OK");

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);  // CS driven manually
  // Weak pull-up on MISO: if the CC1101 is missing or unpowered, SO floats and we read 1
  // ("NO RESPONSE") instead of a misleading 0x00. Done through ESP-IDF on purpose:
  // Arduino pinMode() on a pin owned by SPI would detach it from the SPI peripheral,
  // and every byte would then read as 0x00. digitalRead() still works on the pin.
  gpio_pulldown_dis((gpio_num_t)PIN_MISO);  // the line check above left a pull-down on
  gpio_pullup_en((gpio_num_t)PIN_MISO);

  Serial.print("Reset: ");
  Serial.println(resetChip() ? "OK" : "FAILED (check power, CSn and SO wiring)");

  printReg("PARTNUM", readReg(READ_BURST | STATUS_PARTNUM), 0x00);
  int ver = readReg(READ_BURST | STATUS_VERSION);
  printReg("VERSION", ver, -1);
  Serial.println("  (TI datasheet lists 0x14 for current silicon; clones may differ)");
  printReg("IOCFG2", readReg(READ_SINGLE | REG_IOCFG2), 0x29);
  printReg("FREQ2", readReg(READ_SINGLE | REG_FREQ2), 0x1E);

  // Write/read-back: proves the MOSI direction works too.
  writeReg(REG_ADDR, 0x5A);
  printReg("ADDR <-5A", readReg(READ_SINGLE | REG_ADDR), 0x5A);
  writeReg(REG_ADDR, 0x00);
  printReg("ADDR <-00", readReg(READ_SINGLE | REG_ADDR), 0x00);

  int ms = readReg(READ_BURST | STATUS_MARCSTATE);
  printReg("MARCSTATE", ms, 0x01);  // 0x01 = IDLE
  Serial.printf("  status byte 0x%02X -> CHIP_RDYn=%d, STATE=%s, FIFO=%d\n", lastStatus,
                lastStatus >> 7, stateName(lastStatus), lastStatus & 0x0F);
  Serial.println("\nLoop: reading PARTNUM + VERSION every 2 s (for the logic analyzer)");
}

void loop() {
  int p = readReg(READ_BURST | STATUS_PARTNUM);
  int v = readReg(READ_BURST | STATUS_VERSION);
  Serial.printf("PARTNUM=0x%02X VERSION=0x%02X status=0x%02X\n", p & 0xFF, v & 0xFF, lastStatus);
  delay(2000);
}
