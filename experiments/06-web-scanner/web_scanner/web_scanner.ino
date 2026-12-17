// Experiment 06 — CC1101 scanner with a web page served by the ESP32 (RX only)
//
// The ESP32 creates its own Wi-Fi network (wifi_config.h). Connect a phone/PC to it and
// open http://192.168.4.1 : live spectrum + waterfall, band presets, custom range.
//
// Two tasks run in parallel:
//   scanner task (core 0) - retunes the CC1101 step by step, measures RSSI, publishes a sweep
//   loop()       (core 1) - web server: serves the page and the latest sweep as JSON
// The page polls GET /api/sweep a few times per second; POST-free on purpose (simple fetch).
//
// Radio part is experiment 05 unchanged: same wiring, TEST0 = 0x0B, quiet SPI between reads.

#include <SPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include "wifi_config.h"
#include "index_html.h"

const int PIN_CS = 10, PIN_MOSI = 11, PIN_SCK = 12, PIN_MISO = 13;
SPISettings cc1101Spi(4000000, MSBFIRST, SPI_MODE0);
const double XOSC_HZ = 26e6;
const int RSSI_OFFSET_DB = 74;
const uint16_t RSSI_PAUSE_US = 300;

// ---------------- CC1101 (from experiment 05) ----------------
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
  FREND1 = 0x21, FSCAL1 = 0x25, TEST2 = 0x2C, TEST1 = 0x2D, TEST0 = 0x2E,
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
void configureRadio() {
  writeReg(MDMCFG4, 0x8C);  // RX filter 203 kHz
  writeReg(MCSM0, 0x18);    // auto-calibrate on IDLE->RX
  writeReg(FSCTRL1, 0x06);
  writeReg(FREND1, 0x56);
  writeReg(TEST2, 0x81);
  writeReg(TEST1, 0x35);
  writeReg(TEST0, 0x0B);    // keep VCO selection calibration on (experiment 05)
}
int toDbm(uint8_t raw) { return (raw >= 128 ? (int)raw - 256 : raw) / 2 - RSSI_OFFSET_DB; }

volatile uint32_t calFailCount = 0;
int measure(float mhz, uint16_t dwellUs) {
  strobe(SIDLE);
  uint32_t fw = (uint32_t)(mhz * 1e6 * 65536.0 / XOSC_HZ + 0.5);
  writeReg(FREQ2, fw >> 16);
  writeReg(FREQ1, fw >> 8);
  writeReg(FREQ0, fw);
  strobe(SRX);
  uint32_t t0 = micros();
  while ((readStatus(MARCSTATE) & 0x1F) != 0x0D && micros() - t0 < 3000) {}
  if (readRaw(0x80 | FSCAL1) == 0x3F) calFailCount++;
  delayMicroseconds(250);
  int best = -128;
  t0 = micros();
  while (micros() - t0 < dwellUs) {
    delayMicroseconds(RSSI_PAUSE_US);
    best = max(best, toDbm(readStatus(RSSI)));
  }
  return best;
}

// ---------------- shared state between the two tasks ----------------
struct Band { float start, stop, step; uint16_t dwellUs; };
const int MAX_STEPS = 401;

portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
Band requested = {420.0, 450.0, 0.2, 1500};   // written by web handler, read by scanner
volatile bool bandChanged = false;
Band published;                              // last complete sweep, read by web handler
int8_t publishedDbm[MAX_STEPS];
int publishedN = 0;
uint32_t publishedSeq = 0, publishedMs = 0;

// CC1101 frequency ranges (datasheet): 300-348, 387-464, 779-928 MHz.
bool inRange(float mhz) {
  return (mhz >= 300 && mhz <= 348) || (mhz >= 387 && mhz <= 464) || (mhz >= 779 && mhz <= 928);
}

void scannerTask(void *) {
  static int8_t work[MAX_STEPS];
  for (;;) {
    Band b;
    portENTER_CRITICAL(&mux);
    b = requested;
    bandChanged = false;
    portEXIT_CRITICAL(&mux);

    int n = min(MAX_STEPS, (int)lroundf((b.stop - b.start) / b.step) + 1);
    uint32_t t0 = millis();
    bool aborted = false;
    for (int i = 0; i < n; i++) {
      float f = b.start + i * b.step;
      work[i] = inRange(f) ? constrain(measure(f, b.dwellUs), -128, 0) : -128;
      if (bandChanged) { aborted = true; break; }  // user picked another band: start over
    }
    if (!aborted) {
      portENTER_CRITICAL(&mux);
      memcpy(publishedDbm, work, n);
      publishedN = n;
      published = b;
      publishedSeq++;
      publishedMs = millis() - t0;
      portEXIT_CRITICAL(&mux);
    }
    vTaskDelay(1);  // let the idle task on this core run (task watchdog)
  }
}

// ---------------- web server ----------------
WebServer server(80);

void handleSweep() {
  static int8_t copy[MAX_STEPS];
  Band b; int n; uint32_t seq, ms;
  portENTER_CRITICAL(&mux);
  b = published; n = publishedN; seq = publishedSeq; ms = publishedMs;
  memcpy(copy, publishedDbm, n);
  portEXIT_CRITICAL(&mux);

  String json;
  json.reserve(120 + n * 5);
  json += "{\"start\":" + String(b.start, 2) + ",\"stop\":" + String(b.stop, 2) + ",\"step\":" + String(b.step, 3);
  json += ",\"n\":" + String(n) + ",\"seq\":" + String(seq) + ",\"ms\":" + String(ms) + ",\"dbm\":[";
  for (int i = 0; i < n; i++) { if (i) json += ','; json += copy[i]; }
  json += "]}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

// GET /api/band?start=420&stop=450[&step=0.2]
void handleBand() {
  float start = server.arg("start").toFloat(), stop = server.arg("stop").toFloat();
  float step = server.hasArg("step") ? server.arg("step").toFloat() : 0.2f;
  if (!(stop > start) || !inRange(start) || !inRange(stop) || step < 0.05f || step > 1.0f) {
    server.send(400, "text/plain; charset=utf-8",
                "Діапазон поза межами CC1101: 300–348, 387–464, 779–928 МГц (від < до)");
    return;
  }
  if ((stop - start) / step + 1 > MAX_STEPS) step = (stop - start) / (MAX_STEPS - 1);
  // 4.7 ms dwell in the phone uplink so a GSM burst (every 4.615 ms) is never missed.
  uint16_t dwell = (start < 915 && stop > 880) ? 4700 : 1500;
  portENTER_CRITICAL(&mux);
  requested = {start, stop, step, dwell};
  bandChanged = true;
  portEXIT_CRITICAL(&mux);
  server.send(200, "text/plain", "ok");
  Serial.printf("Band -> %.1f..%.1f MHz step %.0f kHz dwell %u us\n", start, stop, step * 1000, dwell);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n=== Experiment 06: web scanner (RX only) ===");

  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  gpio_pullup_en((gpio_num_t)PIN_MISO);
  if (!resetChip()) { Serial.println("CC1101 does not answer - check wiring"); while (true) delay(1000); }
  configureRadio();
  Serial.printf("CC1101 VERSION=0x%02X\n", readStatus(0x31));

  WiFi.mode(WIFI_AP);
  bool ok = WiFi.softAP(AP_SSID, AP_PASS);
  Serial.printf("Wi-Fi AP \"%s\" %s, open http://%s\n", AP_SSID, ok ? "started" : "FAILED",
                WiFi.softAPIP().toString().c_str());

  server.on("/", [] { server.send(200, "text/html; charset=utf-8", INDEX_HTML); });
  server.on("/api/sweep", handleSweep);
  server.on("/api/band", handleBand);
  server.onNotFound([] { server.send(404, "text/plain", "not found"); });
  server.begin();

  xTaskCreatePinnedToCore(scannerTask, "scanner", 4096, nullptr, 1, nullptr, 0);
}

uint32_t lastReport = 0;
void loop() {
  server.handleClient();
  if (millis() - lastReport > 10000) {
    lastReport = millis();
    uint32_t seq, ms;
    portENTER_CRITICAL(&mux); seq = publishedSeq; ms = publishedMs; portEXIT_CRITICAL(&mux);
    Serial.printf("sweeps=%lu last=%lu ms clients=%d calFail=%lu\n", (unsigned long)seq, (unsigned long)ms,
                  WiFi.softAPgetStationNum(), (unsigned long)calFailCount);
  }
  delay(2);
}
