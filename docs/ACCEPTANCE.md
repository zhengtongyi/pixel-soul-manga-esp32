# Pixel Soul Manga Acceptance Criteria

| Field | Value |
|---|---|
| Version | v0.1 |
| Status | Frozen for MVP Development |

## 1. Button Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-KEY-001 | KEY and BOOT_KEY input must be debounced. | P0 |
| AC-KEY-002 | BOOT short press returns one level or exits current mode. | P0 |
| AC-KEY-003 | BOOT long press enters Chat from Home, Game, or Info. | P0 |
| AC-KEY-004 | BOOT double click returns Home from any page. | P0 |
| AC-KEY-005 | BOOT long press must not also trigger BOOT short press. | P0 |
| AC-KEY-006 | KEY short press performs the current page primary action. | P0 |
| AC-KEY-007 | KEY long press performs the current page secondary action where defined. | P1 |

## 2. Page Navigation Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-NAV-001 | Device boots into Home page after initialization. | P0 |
| AC-NAV-002 | KEY short press cycles Home -> Game -> Info -> Home. | P0 |
| AC-NAV-003 | Chat records previous page when entered. | P0 |
| AC-NAV-004 | BOOT short press in Chat returns to previous page. | P0 |
| AC-NAV-005 | BOOT double click always returns Home. | P0 |
| AC-NAV-006 | Page switch response time is less than 300 ms under normal conditions. | P1 |

## 3. Home Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-HOME-001 | Home displays top status bar with time, title, Wi-Fi, and battery. | P0 |
| AC-HOME-002 | Home displays mascot and greeting bubble. | P0 |
| AC-HOME-003 | Home displays date and large time card. | P0 |
| AC-HOME-004 | Home displays temperature and humidity card. | P0 |
| AC-HOME-005 | Time updates at least once per minute. | P0 |
| AC-HOME-006 | Sensor values update every 3-5 seconds or show last known value. | P1 |
| AC-HOME-007 | If sensor read fails, temperature/humidity display uses `--`. | P1 |

## 4. Chat Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-CHAT-001 | Chat displays user bubble, AI bubble, mascot, status pill, and footer. | P0 |
| AC-CHAT-002 | Chat supports LISTENING state. | P0 |
| AC-CHAT-003 | Chat supports THINKING state. | P0 |
| AC-CHAT-004 | Chat supports SPEAKING state. | P0 |
| AC-CHAT-005 | Chat supports ERROR state when AI/network/audio fails. | P0 |
| AC-CHAT-006 | Only latest user/AI exchange is displayed in MVP. | P1 |
| AC-CHAT-007 | BOOT short press exits Chat without crash. | P0 |
| AC-CHAT-008 | BOOT long press inside Chat restarts listening. | P1 |

## 5. Game Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-GAME-001 | Game displays wooden fish, mascot, combo, score, and footer. | P0 |
| AC-GAME-002 | KEY short press increments combo and score. | P0 |
| AC-GAME-003 | UI shows `功德 +1` feedback after KEY tap. | P0 |
| AC-GAME-004 | KEY long press resets current round if implemented. | P1 |
| AC-GAME-005 | BOOT short press exits Game. | P0 |

## 6. Info Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-INFO-001 | Info displays Wi-Fi status. | P0 |
| AC-INFO-002 | Info displays IP address when available. | P0 |
| AC-INFO-003 | Info displays AI service status. | P0 |
| AC-INFO-004 | Info displays SD card status. | P0 |
| AC-INFO-005 | Info displays Mic status. | P0 |
| AC-INFO-006 | Info displays Sensor value/status. | P0 |
| AC-INFO-007 | Info displays Battery status if available; otherwise uses placeholder. | P1 |
| AC-INFO-008 | KEY short press switches info group if multiple groups exist. | P1 |

## 7. UI Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-UI-001 | UI is designed for 400x300 landscape. | P0 |
| AC-UI-002 | UI uses pure black/white rendering and does not depend on grayscale. | P0 |
| AC-UI-003 | Text remains readable on real device. | P0 |
| AC-UI-004 | Ordinary borders are at least 2 px wide. | P1 |
| AC-UI-005 | Chinese body text is no smaller than the chosen readable bitmap font baseline. | P0 |
| AC-UI-006 | Full-screen RGB image assets are not used as the main runtime UI implementation. | P1 |

## 8. System Acceptance

| ID | Criteria | Priority |
|---|---|---|
| AC-SYS-001 | Device can run for at least 2 hours during MVP demo without crash. | P0 |
| AC-SYS-002 | Wi-Fi disconnect does not freeze UI. | P0 |
| AC-SYS-003 | SD card missing does not prevent Home from loading. | P0 |
| AC-SYS-004 | Sensor failure does not crash UI. | P0 |
| AC-SYS-005 | AI failure can be surfaced in Chat and Info. | P0 |
| AC-SYS-006 | Logs include page transitions and button events for debugging. | P1 |
