# ROADMAP

Позначки: `[ ]` не почато · `[~]` у роботі · `[x]` підтверджено користувачем

## Phase 0 — Environment Setup  `[~]`
- [x] Перевірити наявні інструменти (див. PROGRESS.md, 2026-12-17)
- [x] Драйвер логічного аналізатора (WinUSB через Zadig) + PulseView бачить пристрій
- [x] Arduino Uno: завантаження прошивки та читання Serial
- [ ] ESP32-S3: завантаження прошивки та Serial Monitor
- [ ] Вибір інструменту збірки для ESP32 (PlatformIO або Arduino CLI) — узгодити

## Phase 1 — Digital Protocol Analysis  `[~]`
- [x] 01 UART: Arduino → PulseView, ручний розбір кадрів
- [ ] 02 UART: інші baud rate, парність, помилки синхронізації
- [ ] 03 SPI
- [ ] 04 I²C

## Phase 2 — RFID LF 125 kHz (RDM6300)  `[ ]`
## Phase 3 — RFID HF / NFC 13.56 MHz (PN532)  `[ ]`
## Phase 4 — Sub-GHz, лише приймання / RSSI (CC1101)  `[ ]`
## Phase 5 — Web Dashboard на ESP32  `[ ]`
## Phase 6 — Hardware Integration  `[ ]`

Деталі фаз 2–6 — у початковому плані проєкту; розпочинаються лише після узгодження.
