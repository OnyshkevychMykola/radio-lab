"""Print every byte received on a serial port as HEX, BIN and ASCII.

Arduino IDE Serial Monitor shows only text; this shows the raw bytes so they can be
compared bit by bit with the PulseView capture.

Usage:  pip install pyserial
        python serial_hex.py COM5 [baud]
Close Arduino Serial Monitor first: only one program can open a COM port.
"""
import sys

import serial


def main() -> None:
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    port = sys.argv[1]
    baud = int(sys.argv[2]) if len(sys.argv) > 2 else 9600

    with serial.Serial(port, baud, bytesize=8, parity="N", stopbits=1, timeout=1) as ser:
        print(f"{port} @ {baud} 8N1 — Ctrl+C to stop")
        print("HEX   BIN        ASCII")
        while True:
            data = ser.read(1)
            if not data:
                continue
            b = data[0]
            char = chr(b) if 32 <= b < 127 else {10: "\\n", 13: "\\r"}.get(b, ".")
            print(f"0x{b:02X}  {b:08b}  {char}")
            if b == 0x0A:
                print("-" * 22)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
