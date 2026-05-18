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


if __name__ == "__main__":
    unittest.main()
