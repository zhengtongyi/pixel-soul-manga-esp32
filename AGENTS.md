# AGENTS.md

This repository contains the firmware and product documentation for Pixel Soul Manga, an ESP32-S3 1-bit black-and-white manga-style desktop AI pet terminal.

## Read First

Before making code changes, read:

1. `docs/PRD.md`
2. `docs/UI_SPEC.md`
3. `docs/ACCEPTANCE.md`
4. `docs/ARCHITECTURE.md`

Do not expand the MVP scope unless the user explicitly requests it.

## Project Constraints

- Display is 400x300 landscape.
- Display output is effectively 1-bit black/white.
- Do not rely on grayscale, gradients, shadows, transparency, antialiasing, or full-screen rich bitmap illustrations.
- Prefer LVGL primitives: labels, rectangles, lines, simple icons, and small sprite bitmaps.
- Use thick 2-3 px borders and large readable text.
- Chinese text must remain readable on a 1-bit screen; avoid tiny fonts.
- Animation must be low frame rate and resource-light.

## UI Page Model

MVP pages:

- Home
- Chat
- Game
- Info

Global navigation:

- Home --KEY short--> Game --KEY short--> Info --KEY short--> Home
- Any page --BOOT long--> Chat
- Any page --BOOT double click--> Home
- Chat --BOOT short--> previous page

## Button Model

- KEY is the current page action key.
- BOOT_KEY is the global navigation key.
- BOOT short press: back one level.
- BOOT long press: enter Chat.
- BOOT double click: return Home.

Recommended detection thresholds:

- Debounce: 30 ms
- Double-click window: 250-300 ms
- Long-press threshold: 800 ms

Long press must not also trigger short press.

## Suggested Firmware Modules

- `ButtonManager`: debounce, short/long/double click recognition.
- `PageManager`: page stack, previous page, Home fallback.
- `EventBus`: button events, sensor events, AI state events, system state events.
- `UiStatusBar`: top status bar component.
- `UiFooterBar`: bottom KEY/BOOT hint component.
- `UiMascot`: mascot sprite/state component.
- `SensorService`: SHTC3 temperature/humidity.
- `RtcService`: PCF85063 time.
- `NetworkService`: Wi-Fi and SoftAP/Web provisioning.
- `AudioService`: mic input and speaker/TTS playback.
- `AiService`: xiaozhi-compatible AI conversation layer.

## Build and Test

Use ESP-IDF. If build commands are added, document them here and in `README.md`.

Do not assume a desktop simulator unless one is explicitly added to the project.

## Coding Expectations

- Keep page code small and modular.
- Put shared UI components in reusable modules.
- Avoid hard-coding generated full-screen images for UI pages.
- Use configuration constants for screen dimensions, button thresholds, refresh intervals, and page IDs.
- Add clear logs for state transitions and button events.

## MVP Priority

Build order:

1. Display + LVGL initialization
2. ButtonManager
3. PageManager with empty pages
4. Shared UI components
5. Home
6. Info
7. Game
8. Chat UI state machine
9. AI integration
