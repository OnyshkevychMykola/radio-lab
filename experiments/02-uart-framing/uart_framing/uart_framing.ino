// Experiment 02 — UART frame formats: parity, stop bits, baud rate
//
// Once per second sends a block of 5 segments. Every segment carries the same two
// bytes "AC", but with a different UART configuration:
//
//   #  baud   format  bits per byte  what to look at
//   1  9600   8N1     10             reference, same as experiment 01
//   2  9600   8E1     11             even parity bit before the stop bit
//   3  9600   8O1     11             odd parity bit before the stop bit
//   4  9600   8N2     11             two stop bits -> longer HIGH between bytes
//   5  19200  8N1     10             every bit is half as long
//
// 'A' = 0x41 = 0100 0001 -> two 1-bits   (even count)
// 'C' = 0x43 = 0100 0011 -> three 1-bits (odd count)
// so the parity bit differs between the two bytes inside one segment.
//
// Segments are separated by GAP_MS of idle (HIGH) line so they are easy to tell
// apart in PulseView. Same wiring as experiment 01: D1 (TX) -> analyzer CH0, GND -> GND.

struct Segment {
  unsigned long baud;
  uint8_t config;
};

const Segment SEGMENTS[] = {
  {9600, SERIAL_8N1},
  {9600, SERIAL_8E1},
  {9600, SERIAL_8O1},
  {9600, SERIAL_8N2},
  {19200, SERIAL_8N1},
};
const uint8_t SEGMENT_COUNT = sizeof(SEGMENTS) / sizeof(SEGMENTS[0]);
const unsigned long GAP_MS = 5;

void sendSegment(const Segment &s) {
  // Re-running begin() rewrites the USART baud and frame registers while the
  // transmitter stays enabled, so the TX pin keeps idling HIGH between segments.
  // (Serial.end() would release the pin and let it float — avoided on purpose.)
  Serial.begin(s.baud, s.config);
  Serial.write('A');
  Serial.write('C');
  Serial.flush();  // wait for the last stop bit before changing the format
}

void setup() {
  Serial.begin(9600, SERIAL_8N1);
}

void loop() {
  for (uint8_t i = 0; i < SEGMENT_COUNT; i++) {
    sendSegment(SEGMENTS[i]);
    delay(GAP_MS);
  }
  delay(1000);
}
