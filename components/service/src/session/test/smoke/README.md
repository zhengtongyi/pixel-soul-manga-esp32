# Session-only Smoke

This smoke verifies the device-side Session owner without UI, BOOT, WakeNet, ASR, Agent, Hermes, or TTS provider dependencies.

## Scope

- `TEST_SESSION_SCENARIO_ENABLED=1` runs `test_run_session_scenario()` directly from `app_main`.
- The runner calls `session_start()` and connects to `tools/session_scenario_mock_server.py`.
- The test build uses the normal Session/WebSocketTask path, while the Session adapter bypasses SRService and local TTS playback under `TEST_SESSION_SCENARIO_ENABLED`.
- Mock/scenario fake PCM is written only after Session reports `wake_sent=true` and the runner explicitly enables audio publish.
  `streaming_enabled` remains a legacy snapshot alias for older smoke assertions.

## Run

Start the mock server on Windows:

```powershell
python tools\session_scenario_mock_server.py --host 0.0.0.0 --port 8781 --log-file D:\Tools\ESP-IDF\projects\worktrees\test\session_scenario_mock.log
```

Build and flash the test firmware:

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py -DTEST_SESSION_SCENARIO_ENABLED=1 build
idf.py -p COM6 flash monitor
```

The device URI defaults to:

```text
ws://192.168.1.6:8781
```

Override it at compile time only when needed:

```powershell
idf.py -DTEST_SESSION_SCENARIO_ENABLED=1 -DTEST_SESSION_SCENARIO_URI=ws://192.168.1.6:8781 build
```

## Pass Signal

The serial log must contain:

```text
SESSION_SCENARIO session_01_handshake_wake_gate PASS
SESSION_SCENARIO session_02_single_turn PASS
SESSION_SCENARIO session_03_multi_turn_same_session PASS
SESSION_SCENARIO session_04_turn_replacement PASS
SESSION_SCENARIO session_05_server_busy_keep_active PASS
SESSION_SCENARIO session_06_server_idle_close PASS
SESSION_SCENARIO session_07_client_server_message_timeout PASS
SESSION_SCENARIO session_08_client_stop PASS
TEST_SESSION_SCENARIO: PASS total=8 failed=0
```

The mock log should show `session_start` as the first frame, `wake_start` before any binary frame, and no legacy protocol message names.

## Cloud Gateway Smoke

This smoke verifies the Session owner against the real gateway without UI, BOOT, WakeNet, SR, or local TTS playback.

Scope:

- `TEST_SESSION_CLOUD_SMOKE_ENABLED=1` runs `test_run_session_cloud_smoke()` directly from `app_main`.
- The runner connects to `ws://192.168.1.6:8769` by default.
- The runner waits for `session_start_ack`, lets Session send `wake_start`, observes the wake greeting `output_text`/`SPEAKING` boundary, then drives one selected Session-only cloud scenario.
- While waiting for the wake greeting hard-mute guard, the runner may write ambient noise converted from `audio_brownian_noise.wav` directly to the test `audio_tx_ringbuf`; this does not depend on SR audio publish state.
- During output guard windows, the runner sends best-effort ambient noise at a lower cadence. Temporary TX ringbuf backpressure is logged as `NOISE_TX_SKIP` and does not fail the scenario.
- After the embedded speech sample, the runner sends a finite deterministic `QUIET_TAIL` with pseudo-random int16 samples and RMS below 15, then waits quietly for `turn_new`, so the cloud endpoint can close the utterance deterministically while avoiding an unrealistic all-zero tail.
- Each turn must use a non-empty Server-assigned `turn_id`; `turn_done` must not close the Session.
- Downlink binary audio is drained and counted only; it is not played.

Scenario selector:

```text
TEST_SESSION_CLOUD_SMOKE_SCENARIO=2  cloud_02_weather_multi_turn
TEST_SESSION_CLOUD_SMOKE_SCENARIO=3  cloud_03_output_replacement
TEST_SESSION_CLOUD_SMOKE_SCENARIO=4  cloud_04_stop_exact_projection
```

Audio sources:

```text
D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32\cloud_new\tests\wav\audio_test2\audio_weather1.wav
D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32\cloud_new\tests\wav\audio_test2\audio_weather2.wav
D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32\cloud_new\tests\wav\audio_test2\audio_long_story.wav
D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32\cloud_new\tests\wav\audio_test2\audio_t2.wav
D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32\cloud_new\tests\wav\audio_test2\audio_control1.wav
```

Generated speech includes:

```text
components/service/src/session/test/smoke/session_cloud_weather1_16k.raw.inc
components/service/src/session/test/smoke/session_cloud_weather2_16k.raw.inc
components/service/src/session/test/smoke/session_cloud_long_story_16k.raw.inc
components/service/src/session/test/smoke/session_cloud_interrupt_16k.raw.inc
components/service/src/session/test/smoke/session_cloud_stop_16k.raw.inc
```

Noise source:

```text
D:\Tools\ESP-IDF\projects\worktrees\pixel-soul-cloud-new-asr-streaming\cloud_new\tests\wav\audio_brownian_noise.wav
```

The generated test noise is attenuated by `-30dB` before embedding, so it behaves as low-level ambient noise rather than masking the weather query.

Generated noise include:

```text
components/service/src/session/test/smoke/session_cloud_noise_16k.raw.inc
```

Build:

```powershell
idf.py -DTEST_SESSION_CLOUD_SMOKE_ENABLED=1 -DTEST_SESSION_CLOUD_SMOKE_SCENARIO=2 -DTEST_SESSION_CLOUD_SMOKE_URI=ws://192.168.1.6:8769 build
```

Pass signal:

```text
SESSION_CLOUD_SMOKE cloud_02_weather_multi_turn PASS
TEST_SESSION_CLOUD_SMOKE: PASS total=1 failed=0
```

For `cloud_03_output_replacement`, the long-story turn must remain in `SPEAKING` for the 3.5s output guard, then a second uploaded sample must produce a new `turn_new` and complete normally. If the long output ends before the guard expires, the runner reports `blocked_test_window` instead of treating it as a Session protocol failure.

For `cloud_04_stop_exact_projection`, the stop sample must produce a new turn that returns with `turn_new -> turn_done` and no observed `output_text` for that stop turn. Gateway logs remain the source of truth for whether cloud_new avoided Hermes/TTS calls.
