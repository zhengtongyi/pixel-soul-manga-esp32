# AGENTS example

This file is a sanitized example for AI coding assistants and future maintainers.
Copy it to a local agent instruction file only when the project needs repo-level
assistant rules.

## Language and scope

- Prefer Simplified Chinese for discussion unless the user asks for English.
- Work only inside this device firmware repository unless the user explicitly
  requests another repository.
- Do not commit local build output, logs, secrets, model files, personal audio
  samples, cloud provider records, or private environment files.
- Do not stop user-managed WSL instances or other long-running environments
  without explicit confirmation.

## Development baseline

- Target environment: Windows 10/11, ESP-IDF v5.5.3, ESP32-S3.
- Use ESP-IDF PowerShell for build, flash, and monitor commands.
- Keep `dependencies.lock` stable unless the task explicitly asks to update
  managed component versions.
- Build and flash are developer-run operations. This repository does not ship
  local one-click deployment scripts or personal serial-port configuration.

## Code style

- Make the core business flow obvious before adding helper functions.
- Keep module seams clear: upper layers make business decisions; lower layers
  execute narrow capabilities.
- Avoid helper chains that hide the main path. Extract only concrete actions or
  repeated details.
- Prefer fewer states and fewer conditions. Do not persist derived state unless
  it maps to a real business concept.
- Use short names that say what the function does. Put timing, conditions, and
  state details in the function body.
- Keep comments short and useful. Comment non-obvious boundaries, ordering, or
  tradeoffs instead of restating code.

## Device-side architecture

- App code owns page behavior, button semantics, Footer state, and AI Session
  orchestration.
- Service modules own concrete capabilities such as Network, Audio, SR, Session,
  Protocol, WebSocketTask, TTSPlayer, Time, Sensor, and SD status.
- WebSocketTask only pumps text and binary frames; it must not parse business
  protocol JSON.
- SRService owns WakeNet, Voice Activity, and AFE PCM publishing; it must not
  create or own cloud sessions.
- Session owns the device-side AI Session and turn/output context.

## Verification

- Before push, run `git diff --check`.
- For firmware validation, run `idf.py build` from ESP-IDF PowerShell.
- Run host/static tests by module where practical.
- Serial, cloud, and provider smoke tests require the matching local device or
  service environment and should be reported separately from host/static tests.
