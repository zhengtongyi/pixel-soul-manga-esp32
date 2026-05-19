import pathlib
import re
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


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

    def test_sr_turn_is_the_ai_pcm_entry(self) -> None:
        source = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        submit_body = function_body(source, "submit_sr_turn_audio")
        self.assertIn("sr_service_take_turn_audio", submit_body)
        self.assertIn("ai_service_submit_pcm_turn", submit_body)
        self.assertIn("sr_service_release_turn_audio", submit_body)
        self.assertIn("#define APP_AI_MIN_UPLOAD_DURATION_MS 500U", source)
        self.assertIn("submit SR turn begin", submit_body)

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

    def test_sr_service_uses_mrmn_full_duplex_afe(self) -> None:
        header = read_text("components/service/include/sr_service.h")
        source = read_text("components/service/src/sr/sr_service.c")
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

    def test_sr_interrupt_path_is_disabled_until_aec_is_stable(self) -> None:
        source = read_text("components/service/src/sr/sr_service.c")
        body = function_body(source, "should_use_interrupt_path_locked")

        self.assertIn("return false;", body)
        self.assertNotIn("AI_SERVICE_STATE_SPEAKING ||", body)
        self.assertNotIn("s_sr.playback_active ||", body)


if __name__ == "__main__":
    unittest.main()
