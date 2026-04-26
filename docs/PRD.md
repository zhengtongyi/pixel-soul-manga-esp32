# Pixel Soul Manga MVP PRD

| Field | Value |
|---|---|
| Product | Pixel Soul Manga |
| Version | v0.1 |
| Status | Frozen for MVP Development |
| Hardware | ESP32-S3-RLCD-4.2 class device |
| Screen | 400x300 landscape, 1-bit black/white |
| Inputs | KEY + BOOT_KEY |
| Target | Personal embedded AI portfolio project |

## 1. Product Background

Many ESP32 AI assistant projects focus on voice conversation and basic status display. Pixel Soul Manga aims to turn that capability into a more complete product prototype: a small desktop AI pet with a 1-bit manga-style UI, a visible character, basic environmental awareness, and lightweight local interaction.

The project is intended both as a practical embedded learning project and as a portfolio-quality demonstration of product thinking, firmware architecture, UI implementation, and multi-peripheral integration.

## 2. Product Positioning

Pixel Soul Manga is a black-and-white manga-style desktop AI pet terminal. It is not just a clock, sensor display, or voice speaker. It presents AI as a character on a small reflective display, combining:

- Desk companion presence
- Time and environment information
- Quick AI voice interaction
- Lightweight mini-game interaction
- Device self-diagnosis/status display

## 3. Product Goals

### User Goals

1. See time, date, temperature, humidity, Wi-Fi, and battery status at a glance.
2. Interact with a visible mascot character instead of a plain information screen.
3. Enter AI conversation quickly from any page.
4. Play a simple button-based mini game when idle.
5. View device status without connecting a debugger.

### Project Goals

1. Validate multi-peripheral integration on ESP32-S3.
2. Validate a practical 1-bit LVGL UI design for a 400x300 screen.
3. Combine local character state with AI conversation state.
4. Produce a project suitable for GitHub, demo video, and interview discussion.

## 4. Target Users and Use Cases

### Target Users

- Embedded development learners
- Desk gadget enthusiasts
- Users interested in small AI pet devices
- Recruiters/interviewers evaluating embedded portfolio projects

### Typical Scenarios

| Scenario | Description |
|---|---|
| Desk glance | User checks time, temperature, humidity, and mascot state on Home. |
| Quick AI question | User long-presses BOOT to enter Chat and asks a question. |
| Idle interaction | User presses KEY in Game to tap the cyber wooden fish. |
| Debug/status check | User enters Info to verify Wi-Fi, AI, SD, Mic, Sensor, and Battery status. |

## 5. MVP Scope

### Included in MVP

1. Four pages: Home, Chat, Game, Info.
2. Global KEY + BOOT_KEY interaction model.
3. Home page with mascot, time/date, temperature/humidity, Wi-Fi and battery indicators.
4. Chat page with Listening / Thinking / Speaking / Error states.
5. Game page with KEY tapping, combo, score, and simple mascot reaction.
6. Info page showing network, AI, storage, mic, sensor, and battery status.
7. SoftAP/Web provisioning as the recommended Wi-Fi configuration path.
8. 1-bit native UI style suitable for real 400x300 black/white display.

### Excluded from MVP

1. Full Settings page with on-device password entry.
2. Complex multi-round chat history.
3. Character growth/leveling system.
4. Multi-character store or skin marketplace.
5. Complex grayscale manga backgrounds.
6. Heavy full-screen bitmap UI resources.
7. Mobile app or BLE provisioning.

## 6. Information Architecture

MVP pages:

```text
Home -> Game -> Info -> Home
Any page --BOOT long--> Chat
Any page --BOOT double click--> Home
Chat --BOOT short--> previous page
```

Chat is a global mode, not just a peer page. It can be entered from any page and returns to the source page when exited.

## 7. Global Interaction Rules

| Input | Meaning |
|---|---|
| KEY short press | Current page primary action |
| KEY long press | Current page secondary action |
| BOOT short press | Back one level / exit current mode |
| BOOT long press | Enter Chat from any page |
| BOOT double click | Return Home from any page |

Recommended button thresholds:

| Event | Threshold |
|---|---|
| Debounce | 30 ms |
| Long press | 800 ms |
| Double click | 250-300 ms |

Long press must not also trigger short press.

## 8. Page Requirements

### 8.1 Home Page

**Goal:** Default desktop companion page.

**Display Content:**

- Top status bar: time, page title, Wi-Fi icon, battery icon.
- Left mascot panel with speech bubble.
- Right top card: date and large current time.
- Right bottom card: temperature and humidity.
- Bottom footer: KEY and BOOT hints.

**Interaction:**

| Input | Behavior |
|---|---|
| KEY short | Next page: Game |
| KEY long | Trigger mascot idle interaction |
| BOOT short | Show “already Home” hint or no-op |
| BOOT long | Enter Chat |
| BOOT double | Stay/return Home |

**Acceptance Summary:** Home must be usable without Wi-Fi and must show time, mascot, and last available sensor values.

### 8.2 Chat Page

**Goal:** Display AI conversation state and recent exchange.

**Display Content:**

- Top status bar with title Chat.
- User bubble with latest user question.
- AI bubble with latest AI answer.
- Mascot listening/thinking/speaking visual state.
- Status pill: LISTENING / THINKING / SPEAKING / ERROR.
- Bottom footer: KEY continue, BOOT back.

**States:**

| State | Meaning |
|---|---|
| Idle | Chat page opened, waiting for conversation start. |
| Listening | Device is recording or waiting for user speech. |
| Thinking | AI request is being processed. |
| Speaking | TTS/audio reply is being played. |
| Error | AI, network, mic, or audio failure occurred. |

**Interaction:**

| Input | Behavior |
|---|---|
| KEY short | Continue next round / interrupt playback depending on state |
| KEY long | Clear current exchange |
| BOOT short | Return to previous page |
| BOOT long | Restart listening |
| BOOT double | Return Home |

### 8.3 Game Page

**Goal:** Provide lightweight interaction using only KEY.

**Display Content:**

- Cyber wooden-fish icon.
- Mascot cheering.
- “功德 +1” burst when tapped.
- Combo count.
- Score.
- Footer controls.

**Interaction:**

| Input | Behavior |
|---|---|
| KEY short | Tap wooden fish, combo +1, score increases |
| KEY long | Reset current round |
| BOOT short | Return previous/Home |
| BOOT long | Enter Chat |
| BOOT double | Return Home |

### 8.4 Info Page

**Goal:** Device diagnostic/status display.

**Display Content:**

- Wi-Fi status
- IP address
- AI service status
- SD card status
- Mic status
- Sensor status
- Battery status

**Interaction:**

| Input | Behavior |
|---|---|
| KEY short | Switch info group/page |
| KEY long | Refresh/self-check |
| BOOT short | Return previous/Home |
| BOOT long | Enter Chat |
| BOOT double | Return Home |

## 9. UI Prototypes

The MVP uses low-complexity 1-bit UI prototypes. These are implementation targets, not rich grayscale concept art.

| Page | Prototype |
|---|---|
| Home | `docs/ui/home_1bit.png` |
| Chat | `docs/ui/chat_1bit.png` |
| Game | `docs/ui/game_1bit.png` |
| Info | `docs/ui/info_1bit.png` |

## 10. Visual Style Requirements

The UI must be designed as native 1-bit black/white, not as grayscale art converted after the fact.

Required style:

- Pure black and pure white.
- Thick borders and clear panel structure.
- Large readable text.
- Sparse manga accents.
- Simple mascot sprites.
- Minimal or no halftone.

Forbidden for MVP:

- Gradients.
- Soft shadows.
- Transparent overlays.
- Complex grayscale backgrounds.
- Dense screentone covering large areas.
- Full-screen static bitmap UI as the main implementation method.

## 11. Configuration Strategy

MVP should not implement complex on-device Settings. Wi-Fi provisioning should be done using SoftAP/Web configuration.

When not configured, the screen should show setup instructions such as:

```text
Wi-Fi 未连接
连接热点: PixelSoul_Setup
浏览器打开: 192.168.4.1
```

Info displays current configuration state but does not require complex editing on the device.

## 12. Exception and Error States

| Error | UI Behavior | System Behavior |
|---|---|---|
| Wi-Fi disconnected | Wi-Fi icon indicates disconnected; Info shows Not Connected | Chat unavailable or falls back to local response |
| AI offline | Chat shows AI Offline/Error | Do not crash; return to previous page allowed |
| SD card missing | Info shows SD Error | Use built-in default assets |
| Sensor read failed | Home shows `--` for readings | Retry periodically |
| Mic unavailable | Info shows Mic Error | Chat shows mic error |
| Low battery | Battery icon low; optional warning bubble | Reduce refresh rate if implemented |

## 13. Non-Functional Requirements

| Requirement | Target |
|---|---|
| Page switch response | < 300 ms |
| Button debounce | Stable, no double-trigger |
| Home refresh | Time every minute; sensor every 3-5 s |
| Mascot idle animation | <= 2 fps |
| Chat animation | <= 6 fps |
| Continuous operation | MVP should run for at least 2 hours without crash |
| UI readability | Chinese text readable on 400x300 1-bit screen |

## 14. Version Plan

### MVP v0.1

- Four pages.
- Button navigation.
- 1-bit UI.
- Basic sensor/time/status display.
- Basic Chat UI state.
- Game tap interaction.
- Info diagnostic page.

### v0.2

- AI conversation integration.
- TTS/audio state sync.
- SoftAP/Web provisioning.
- Improved mascot states.

### v0.3

- SD-card resource packs.
- More character expressions.
- More robust error handling.
- Demo polish and README documentation.
