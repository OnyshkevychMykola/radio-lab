// Experiment 01 — UART test signal for PulseView
//
// Sends a short frame with known content once per second on the hardware UART
// (pin D1 = TX). The same bytes go to the USB bridge, so Serial Monitor and the
// logic analyzer see exactly the same data.
//
// Frame: 'U' 'A' <digit 0..9> '\n'   ->   0x55 0x41 0x30..0x39 0x0A
//   'U' = 0x55 = 01010101 : alternating bits, ideal for measuring the bit time
//   'A' = 0x41 = 01000001 : asymmetric, shows the LSB-first bit order
//   digit                 : changes every frame, lets you match a capture to a
//                           specific line in Serial Monitor
//
// Pin D2 is a sync marker: HIGH for the whole time the frame is on the wire.
// Use it as the PulseView trigger (rising edge on its channel).

const uint8_t SYNC_PIN = 2;
const unsigned long BAUD = 9600;  // 8 data bits, no parity, 1 stop bit (8N1) — Arduino default

uint8_t counter = 0;

void setup() {
  pinMode(SYNC_PIN, OUTPUT);
  digitalWrite(SYNC_PIN, LOW);
  Serial.begin(BAUD, SERIAL_8N1);
}

void loop() {
  digitalWrite(SYNC_PIN, HIGH);

  Serial.write('U');
  Serial.write('A');
  Serial.write('0' + counter);
  Serial.write('\n');
  // Serial.write() only puts bytes into a TX buffer; the UART hardware shifts
  // them out in the background. flush() blocks until the last stop bit is sent,
  // so the sync pulse covers the whole frame.
  Serial.flush();

  digitalWrite(SYNC_PIN, LOW);

  counter = (counter + 1) % 10;
  delay(1000);
}
