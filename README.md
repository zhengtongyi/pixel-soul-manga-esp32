# Pixel Soul Manga

Pixel Soul Manga is an ESP32-S3 based 1-bit black-and-white manga-style desktop AI pet terminal.

It combines a 400x300 reflective monochrome display, a simple cat-like pixel mascot, environmental sensing, lightweight mini-game interaction, and AI voice conversation into a small desktop companion device.

## Product Positioning

Pixel Soul Manga is not a generic clock, sensor display, or voice speaker. It is a character-driven embedded AI device. The core user experience is: the device lives on the desk, shows useful status at a glance, reacts through a mascot, supports quick AI conversation, and provides light playful interaction.

## MVP Pages

| Page | Purpose |
|---|---|
| Home | Main desktop companion page: time, date, temperature, humidity, mascot |
| Chat | AI voice conversation state: listening, thinking, speaking |
| Game | Lightweight cyber wooden-fish mini game using KEY |
| Info | Device diagnostic/status page |

## Hardware Assumptions

- MCU: ESP32-S3
- Display: 400x300 landscape, 1-bit black/white reflective LCD
- Input: KEY + BOOT_KEY
- Sensor: SHTC3 temperature/humidity sensor
- RTC: PCF85063
- Audio input: ES7210 microphone codec / mic path
- Audio output: ES8311 speaker codec
- Storage: Micro SD card
- Network: Wi-Fi

## Key Interaction Model

| Button Event | Global Meaning |
|---|---|
| KEY short press | Current-page primary action |
| KEY long press | Current-page secondary action |
| BOOT short press | Back one level / exit current mode |
| BOOT long press | Enter Chat from any page |
| BOOT double click | Return Home from any page |

## Documentation

- Product requirements: [`docs/PRD.md`](docs/PRD.md)
- UI implementation rules: [`docs/UI_SPEC.md`](docs/UI_SPEC.md)
- Acceptance criteria: [`docs/ACCEPTANCE.md`](docs/ACCEPTANCE.md)
- Technical architecture: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)
- Decision log: [`docs/DECISIONS.md`](docs/DECISIONS.md)

## Current Status

MVP v0.1 planning baseline frozen. Development should start from the page framework and button event manager before integrating AI conversation.
