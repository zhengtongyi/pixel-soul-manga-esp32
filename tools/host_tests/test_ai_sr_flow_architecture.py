import pathlib
import re
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def read_sr_private_sources() -> str:
    return "\n".join(
        read_text(path)
        for path in (
            "components/service/src/sr/sr_service.c",
            "components/service/src/sr/sr_service_helpers.c",
            "components/service/src/sr/sr_service_internal.h",
        )
    )


def function_body(source: str, name: str) -> str:
    match = re.search(rf"static .* {name}\([^)]*\)\s*\{{", source)
    if match is None:
        raise AssertionError(f"missing function {name}")

    depth = 0
    for index in range(match.end() - 1, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[match.start():index + 1]

    raise AssertionError(f"unterminated function {name}")


class AiSrFlowArchitectureTests(unittest.TestCase):
    def test_ai_service_has_no_direct_recording_api(self) -> None:
        header = read_text("components/service/include/ai_service.h")
        source = read_text("components/service/src/ai/ai_service.c")
        audio_header = read_text("components/service/include/audio_service.h")

        ai_forbidden = (
            "ai_service_record_and_submit_turn",
            "ai_service_record_hold_start",
            "ai_service_record_hold_stop",
            "AI_CMD_RECORD",
            "AUDIO_INPUT_OWNER_RECORDING",
            "audio_service_start_input",
            "audio_service_read_input",
        )
        for token in ai_forbidden:
            self.assertNotIn(token, header)
            self.assertNotIn(token, source)

        audio_forbidden = (
            "AUDIO_INPUT_OWNER_RECORDING",
        )
        for token in audio_forbidden:
            self.assertNotIn(token, audio_header)

    def test_key_dispatch_does_not_call_ai_service(self) -> None:
        source = read_text("components/app_application/src/app_flow/app_input_policy.c")
        key_body = function_body(source, "handle_key_button")
        self.assertNotIn("ai_service_", key_body)
        self.assertIn("app_nav_flow_handle_key_button(action)", key_body)

    def test_ai_service_consumes_sr_speech_events(self) -> None:
        app_flow = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        controller = read_text("components/service/src/ai/ai_service.c")
        speech_body = function_body(worker, "handle_sr_speech_end")

        self.assertNotIn("sr_service_", app_flow)
        self.assertIn("static void ai_service_on_sr_event", controller)
        self.assertIn("AI_CMD_SR_EVENT", controller)
        self.assertIn("sr_service_take_speech_end_audio", speech_body)
        self.assertIn("handle_submit_pcm_turn(&submit)", speech_body)
        self.assertIn("sr_service_release_speech_audio", speech_body)
        self.assertIn("#define AI_SERVICE_MIN_UPLOAD_DURATION_MS 500U", worker)

    def test_no_speech_timeout_is_not_owned_by_app_flow(self) -> None:
        source = read_text("components/app_application/src/app_flow/app_ai_flow.c")

        self.assertIn("case AI_SERVICE_EVENT_LISTENING:", source)
        self.assertIn("case AI_SERVICE_EVENT_THINKING:", source)
        self.assertNotIn("APP_AI_NO_SPEECH_TIMEOUT_MS", source)
        self.assertNotIn("s_listening_since_ms", source)
        self.assertNotIn("s_no_speech_timeout_armed", source)
        self.assertNotIn("sr_service_snapshot_t sr = sr_service_get_snapshot();", source)
        self.assertNotIn("sr.speech_active", source)
        self.assertIn("void app_ai_flow_poll(void)\n{\n}", source)

    def test_sr_service_is_independent_event_source(self) -> None:
        header = read_text("components/service/include/sr_service.h")
        source = read_sr_private_sources()
        ai_source = read_text("components/service/src/ai/ai_service.c")

        self.assertNotIn('#include "ai_service.h"', header)
        self.assertNotIn("ai_service_state_t", header)
        self.assertNotIn("sr_service_set_ai_state", header)
        self.assertNotIn("sr_service_set_playback_active", header)
        self.assertNotIn("sr_service_set_enabled", header)
        self.assertIn("esp_err_t sr_service_set_active(bool active)", header)
        self.assertIn("start_active", header)
        self.assertIn("sr_service_take_speech_end_audio", header)
        self.assertIn("sr_service_release_speech_audio", header)
        self.assertNotIn("playback_guard", header)
        self.assertNotIn("SR_SERVICE_STATE_PLAYBACK_GUARD", header)

        self.assertNotIn("AI_SERVICE_STATE_", source)
        self.assertNotIn("playback_guard", source)
        self.assertNotIn("sr_service_set_playback_active", source)
        self.assertIn("sr_service_set_active(true)", ai_source)
        self.assertIn("sr_service_set_active(false)", ai_source)
        self.assertIn('"src/sr/sr_service_helpers.c"', read_text("components/service/CMakeLists.txt"))

    def test_sr_service_uses_mrmn_full_duplex_afe(self) -> None:
        header = read_text("components/service/include/sr_service.h")
        source = read_sr_private_sources()
        audio_header = read_text("components/service/include/audio_service.h")
        audio_source = read_text("components/service/src/audio/audio_service.c")

        self.assertIn('#define SR_SERVICE_CHANNEL_COUNT          1U', header)
        self.assertIn('#define SR_SERVICE_INPUT_CHANNEL_COUNT    4U', header)
        self.assertIn('#define SR_SERVICE_AFE_INPUT_FORMAT       "MRMN"', header)
        self.assertIn("实测 ES7210 TDM slot 为 M/R/M/N", header)
        self.assertIn("AUDIO_SERVICE_SR_AEC_MIC_SELECT           0x07U", audio_header)
        self.assertIn("config->channel_count == 4", audio_source)

        self.assertIn("afe_config_init(SR_SERVICE_AFE_INPUT_FORMAT", source)
        self.assertIn("AFE_TYPE_FD", source)
        self.assertIn("AEC_MODE_FD_LOW_COST", source)
        self.assertIn("AEC_NLP_LEVEL_AGGR", source)
        self.assertIn("afe_cfg->vad_mode = VAD_MODE_2;", source)
        self.assertIn("#define SR_SERVICE_AFE_VAD_MIN_SPEECH_MS   256", source)
        self.assertIn("#define SR_SERVICE_AFE_VAD_MIN_NOISE_MS    800", source)
        self.assertIn("#define SR_SERVICE_AFE_VAD_DELAY_MS        256", source)
        self.assertIn("#define SR_SERVICE_FETCH_TIMEOUT_MS        2000U", source)
        self.assertIn("afe_cfg->vad_min_speech_ms = SR_SERVICE_AFE_VAD_MIN_SPEECH_MS;", source)
        self.assertIn("afe_cfg->vad_min_noise_ms = SR_SERVICE_AFE_VAD_MIN_NOISE_MS;", source)
        self.assertIn("afe_cfg->vad_delay_ms = SR_SERVICE_AFE_VAD_DELAY_MS;", source)
        self.assertIn("#define SR_SERVICE_MIC_GAIN_DB             27.0f", source)
        self.assertIn(".mic_gain_db = SR_SERVICE_MIC_GAIN_DB", source)
        self.assertIn("#define AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB         24.0f", audio_header)
        self.assertNotIn("afe_cfg->vad_mute_playback", source)
        self.assertIn("#define SR_SERVICE_SPEECH_START_WINDOW_MS 96U", header)
        self.assertIn("#define SR_SERVICE_SILENCE_END_WINDOW_MS  128U", header)
        self.assertIn("#define SR_SERVICE_SPEECH_START_MIN_RMS   0U", header)
        self.assertIn("#define SR_SERVICE_PRE_ROLL_MS            500U", header)
        self.assertIn("DET_MODE_2CH_90", source)
        self.assertIn("AFE_MEMORY_ALLOC_MORE_PSRAM", source)
        self.assertIn(".channel_count = SR_SERVICE_INPUT_CHANNEL_COUNT", source)
        self.assertIn(".mic_select = AUDIO_SERVICE_SR_AEC_MIC_SELECT", source)
        self.assertIn("s_sr.wake_suppress_until_ms = 0;", source)
        self.assertIn("fetch_with_delay", source)
        self.assertIn("pdMS_TO_TICKS(SR_SERVICE_FETCH_TIMEOUT_MS)", source)
        self.assertIn("ulTaskNotifyTake(pdTRUE, portMAX_DELAY)", source)
        self.assertIn("esp_err_t sr_service_set_active(bool active)", source)

    def test_sr_interrupt_path_is_disabled_until_aec_is_stable(self) -> None:
        source = read_text("components/service/src/sr/sr_service.c")
        body = function_body(source, "should_use_interrupt_path_locked")

        self.assertIn("return false;", body)
        self.assertNotIn("AI_SERVICE_STATE_SPEAKING ||", body)
        self.assertNotIn("s_sr.playback_active ||", body)


if __name__ == "__main__":
    unittest.main()
