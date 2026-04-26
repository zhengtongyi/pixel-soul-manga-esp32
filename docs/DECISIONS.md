# Pixel Soul Manga Decision Log

## v0.1 MVP Decisions

| Decision | Status | Reason |
|---|---|---|
| Use 400x300 landscape UI | Accepted | Matches actual hardware orientation. |
| Use 1-bit black/white native UI | Accepted | Real display output cannot preserve grayscale reliably. |
| Use Home / Chat / Game / Info pages | Accepted | Covers companion, AI, play, and diagnostics. |
| Replace Settings with Info for MVP | Accepted | Two-key device is not suitable for complex configuration. |
| Use SoftAP/Web provisioning | Accepted | Avoids on-device password input and avoids mobile app scope. |
| BOOT short = Back | Accepted | Consistent global navigation. |
| BOOT long = Chat | Accepted | Fast AI access from any page. |
| BOOT double = Home | Accepted | Reliable global escape route. |
| KEY = page action | Accepted | Keeps interaction model simple. |
| Avoid full-screen runtime images | Accepted | Reduces resource usage and improves dynamic data rendering. |

## Deferred Decisions

| Topic | Deferred Until | Notes |
|---|---|---|
| Exact AI backend integration | After UI and page framework | Can use xiaozhi-compatible flow. |
| Exact sprite storage format | After display bring-up | Choose based on LVGL and memory. |
| Battery measurement method | Hardware validation | Only show if ADC/battery status is available. |
| Audio/TTS pipeline details | After basic AudioService | Can mock Chat first. |
