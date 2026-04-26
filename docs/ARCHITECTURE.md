# Pixel Soul Manga Technical Architecture

## 1. Overview

The firmware should be structured as an event-driven embedded UI application. Hardware inputs, sensor readings, AI states, and system status updates are converted into events. Page-level UI logic consumes these events and updates the 1-bit LVGL UI.

## 2. Layered Architecture

```text
Application Layer
├── PageManager
├── HomePage
├── ChatPage
├── GamePage
├── InfoPage
├── MascotStateMachine
└── MiniGameController

Service Layer
├── EventBus
├── ButtonManager
├── SensorService
├── RtcService
├── NetworkService
├── AudioService
├── AiService
└── StorageService

Driver / Port Layer
├── Display/RLCD Port
├── LVGL Port
├── GPIO Key Driver
├── SHTC3 Driver
├── PCF85063 Driver
├── ES7210 Mic Path
├── ES8311 Speaker Path
├── SD/FATFS
└── Wi-Fi
```

## 3. Event Model

Recommended event types:

```c
typedef enum {
    EVT_KEY_SHORT,
    EVT_KEY_LONG,
    EVT_BOOT_SHORT,
    EVT_BOOT_LONG,
    EVT_BOOT_DOUBLE,
    EVT_SENSOR_UPDATE,
    EVT_RTC_MINUTE_TICK,
    EVT_WIFI_STATUS,
    EVT_AI_LISTENING,
    EVT_AI_THINKING,
    EVT_AI_SPEAKING,
    EVT_AI_ERROR,
    EVT_AUDIO_DONE,
    EVT_SYSTEM_ERROR,
} app_event_type_t;
```

## 4. Page Manager

Responsibilities:

- Track current page.
- Track previous page when entering Chat.
- Route events to the active page.
- Enforce global BOOT behavior.
- Avoid page-specific code duplicating navigation behavior.

Recommended page enum:

```c
typedef enum {
    PAGE_HOME,
    PAGE_CHAT,
    PAGE_GAME,
    PAGE_INFO,
} page_id_t;
```

## 5. Navigation Rules

```text
KEY short:
- Home -> Game
- Game -> Info
- Info -> Home
- Chat -> continue/interrupt based on Chat state

BOOT short:
- Chat -> previous page
- Other nested pages -> parent page
- Home -> no-op or hint

BOOT long:
- Any page -> Chat

BOOT double:
- Any page -> Home
```

## 6. Chat State Machine

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Listening: enter chat / boot long
    Listening --> Thinking: speech captured
    Thinking --> Speaking: AI response ready
    Speaking --> Listening: KEY continue / auto next
    Speaking --> Idle: playback done
    Listening --> Error: mic/network failure
    Thinking --> Error: AI failure
    Speaking --> Error: audio failure
    Error --> Idle: acknowledge
```

## 7. Mascot State Model

Recommended states:

- Normal
- Happy
- Listening
- Thinking
- Speaking
- Hot
- Dry
- Sleep
- Error

The mascot state should be driven by events, not hard-coded inside each page.

## 8. UI Rendering Strategy

Recommended:

- Use LVGL primitives for panels, labels, lines, and simple shapes.
- Use small 1-bit bitmap sprites for mascot and icons.
- Use reusable components: status bar, footer bar, card, speech bubble.

Avoid:

- Full-screen generated bitmap pages.
- RGB565 full-screen image assets as the core UI.
- Heavy animation or frame-by-frame full-screen refresh.

## 9. Suggested Development Order

1. Bring up display and LVGL flush.
2. Implement ButtonManager.
3. Implement PageManager with blank pages.
4. Implement shared status/footer components.
5. Implement Home static UI.
6. Add RTC and sensor data.
7. Implement Info static and live status.
8. Implement Game page and KEY action.
9. Implement Chat UI state machine.
10. Integrate AI/audio pipeline.

## 10. Risks

| Risk | Mitigation |
|---|---|
| 1-bit visual quality lower than concept art | Use native 1-bit UI rules in UI_SPEC.md |
| Button gesture conflict | Strict event recognition and tests |
| AI integration delays | Build Chat UI state machine first with mock data |
| Full-screen refresh overhead | Keep animation rate low, reduce full redraws if needed |
| Chinese font readability | Test font early on real screen |
