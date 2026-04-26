# Pixel Soul Manga UI Specification

| Field | Value |
|---|---|
| Version | v0.1 |
| Status | Frozen for MVP Development |
| Target Display | 400x300 landscape, 1-bit black/white |
| UI Framework | LVGL recommended |

## 1. Design Principle

The UI must be designed as a native 1-bit interface. Do not design a grayscale interface and rely on threshold conversion. The product style is best described as:

> Game Boy + manga speech bubbles + simple desktop AI pet.

## 2. Screen Layout

All MVP pages use the same root layout:

```text
┌────────────────────────────────────────┐
│ Top Status Bar                         │ 32 px approx
├────────────────────────────────────────┤
│ Main Content Area                      │ 216-220 px approx
├────────────────────────────────────────┤
│ Bottom Footer / Key Hint Bar           │ 44-52 px approx
└────────────────────────────────────────┘
```

Recommended dimensions:

| Region | Height |
|---|---:|
| Top status bar | 28-32 px |
| Main area | 216-224 px |
| Footer bar | 44-52 px |

## 3. Color Rules

Allowed:

- Black: foreground, filled title bar, borders, icons, mascot suit.
- White: background and internal panel fill.
- Optional sparse 1-bit pattern tiles for decorative corners only.

Forbidden:

- Gray fills.
- Gradients.
- Shadow blur.
- Transparency.
- Antialiased soft edges as core design dependency.

## 4. Typography Rules

| Usage | Minimum Size | Notes |
|---|---:|---|
| Top status time | 18-24 px | Pixel/bitmap style preferred |
| Page title | 18-24 px | Centered in top bar |
| Chinese body text | >= 16 px | Avoid dense text |
| Large time | 48-72 px | Main numeric focus |
| Footer hints | 16-20 px | Must be readable |
| Bubble labels | 12-16 px | Use black capsule with white text |

Chinese text must be tested on real device because thresholded glyphs can lose detail.

## 5. Line and Border Rules

| Element | Width |
|---|---:|
| Main panel border | 2-3 px |
| Card border | 2 px |
| Speech bubble border | 2 px |
| Internal separator | 1-2 px |
| Decorative speed line | 2 px preferred |

Avoid clusters of many 1 px lines.

## 6. Component Library

### Top Status Bar

Required on all pages:

- Left: time.
- Center: page title.
- Right: Wi-Fi icon and battery icon.

### Footer Bar

Required on all pages:

- Left action: KEY.
- Right action: BOOT.
- Center divider.

### Card

Usage:

- Time/date card.
- Environment card.
- Score card.
- Info list container.

Card rules:

- 2 px border.
- White background.
- No shadow.
- Use separators instead of visual depth.

### Speech Bubble

Usage:

- Mascot greeting.
- Chat user/AI messages.

Rules:

- 2 px border.
- Large text.
- One or two lines maximum in MVP.
- Avoid long paragraphs.

### Mascot Sprite

Recommended sizes:

- Home mascot: 96x96 to 128x128 area.
- Chat mascot: 80x100 to 100x120 area.
- Footer/Info mascot: small peek 48x48 to 64x64.

Sprite format should be 1-bit or an efficient indexed/bitmap format, not full-screen RGB assets.

## 7. Page Specifications

### 7.1 Home

Layout:

- Left large mascot panel.
- Right stacked date/time and environment cards.
- Footer: `KEY 下一页` and `BOOT长按 对话`.

Implementation risk:

- Keep background sparse.
- Avoid dense city/manga backgrounds.
- Character and text must dominate.

### 7.2 Chat

Layout:

- Left: two speech bubbles, user and AI.
- Right: mascot state.
- Bottom center: status pill.
- Footer: `KEY 继续` and `BOOT 返回`.

States:

- LISTENING
- THINKING
- SPEAKING
- ERROR

Only show the latest exchange in MVP.

### 7.3 Game

Layout:

- Main illustration: simplified wooden fish and mascot.
- Burst text: `功德 +1`.
- Score card: combo and score.
- Footer: `KEY 敲击` and `BOOT 返回`.

Avoid detailed wood grain and heavy manga texture.

### 7.4 Info

Layout:

- Single large status list.
- Optional mascot peek.
- Footer: `KEY 切换` and `BOOT 返回`.

This is the most stable page for 1-bit implementation.

## 8. Animation Rules

| Animation | Max FPS | Notes |
|---|---:|---|
| Home idle blink | 1-2 fps | Optional |
| Chat speaking mouth | 4-6 fps | Two-frame loop enough |
| Chat thinking dots | 1-2 fps | Simple text/icon toggle |
| Game impact | event-based | One or two impact frames |

Avoid continuous high-frame animation.

## 9. Asset Rules

Recommended asset structure:

```text
assets/
├── sprites/
│   ├── pet_idle_0.bin
│   ├── pet_idle_1.bin
│   ├── pet_listen_0.bin
│   ├── pet_think_0.bin
│   ├── pet_speak_0.bin
│   └── pet_speak_1.bin
├── icons/
│   ├── wifi.bin
│   ├── battery.bin
│   ├── temp.bin
│   ├── humidity.bin
│   ├── mic.bin
│   └── sd.bin
└── fonts/
```

Do not use full-screen generated images as runtime UI pages.

## 10. Prototype Images

- `docs/ui/home_1bit.png`
- `docs/ui/chat_1bit.png`
- `docs/ui/game_1bit.png`
- `docs/ui/info_1bit.png`
- `docs/ui/1bit_risk_simulation.png`
