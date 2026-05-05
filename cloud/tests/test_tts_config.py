import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client import ResourceConfigError, ResourceResolver
from clients.tts_client import TtsClient


class TtsConfigTest(unittest.TestCase):
    def write_config(self, resource):
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump({"resources": {"tts": {"default": "test-tts", "items": {"test-tts": resource}}}}, tmp)
        return Path(tmp.name)

    def assert_invalid(self, resource, message):
        with self.assertRaisesRegex(ResourceConfigError, message):
            TtsClient(ResourceResolver(self.write_config(resource)))

    def test_rejects_gradio_tts_without_run_or_call_path(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "gradio_tts",
                "data_spec": [{"kind": "text"}],
            },
            "requires run_path or call_path",
        )

    def test_rejects_gradio_tts_data_type_length_mismatch(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "gradio_tts",
                "run_path": "/gradio_api/run/generate_audio",
                "data_spec": [{"kind": "text"}, {"kind": "metadata", "key": "seed", "default": 0}],
                "data_type": ["textbox"],
            },
            "data_type length",
        )

    def test_rejects_mcp_without_tool_name(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "mcp_streamable_http",
                "data_spec": [{"kind": "text", "key": "text_input"}],
            },
            "mcp_tool_name",
        )

    def test_accepts_mcp_streamable_http_with_valid_config(self):
        config_path = self.write_config({
            "url": "https://example.test/",
            "timeout_ms": 5000,
            "backend": "modelscope",
            "protocol": "http",
            "api_format": "mcp_streamable_http",
            "mcp_tool_name": "generate_tts_audio",
            "data_spec": [{"kind": "text", "key": "text_input"}],
        })

        client = TtsClient(ResourceResolver(config_path))

        self.assertEqual(client.endpoint.options["api_format"], "mcp_streamable_http")
        self.assertEqual(client.endpoint.options["mcp_tool_name"], "generate_tts_audio")

    def test_rejects_mcp_empty_cookie_env(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "mcp_streamable_http",
                "mcp_tool_name": "generate_tts_audio",
                "cookie_env": "",
                "data_spec": [{"kind": "text", "key": "text_input"}],
            },
            "cookie_env",
        )

    def test_accepts_gradio_tts_cookie_env(self):
        config_path = self.write_config({
            "url": "https://example.test/",
            "timeout_ms": 5000,
            "backend": "modelscope",
            "protocol": "http",
            "api_format": "gradio_tts",
            "run_path": "/gradio_api/run/generate_audio",
            "cookie_env": "MODELSCOPE_COOKIE",
            "data_spec": [{"kind": "text"}],
        })

        client = TtsClient(ResourceResolver(config_path))

        self.assertEqual(client.endpoint.options["cookie_env"], "MODELSCOPE_COOKIE")

    def test_rejects_gradio_tts_empty_cookie_env(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "gradio_tts",
                "run_path": "/gradio_api/run/generate_audio",
                "cookie_env": "",
                "data_spec": [{"kind": "text"}],
            },
            "cookie_env",
        )

    def test_rejects_gradio_tts_non_string_cookie_env(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "gradio_tts",
                "run_path": "/gradio_api/run/generate_audio",
                "cookie_env": 123,
                "data_spec": [{"kind": "text"}],
            },
            "cookie_env",
        )

    def test_rejects_required_file_without_key(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "gradio_tts",
                "run_path": "/gradio_api/run/generate_audio",
                "data_spec": [{"kind": "text"}, {"kind": "file", "required": True}],
            },
            "required file spec",
        )

    def test_rejects_prompt_audio_keys_not_matching_required_files(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "backend": "modelscope",
                "protocol": "http",
                "api_format": "gradio_tts",
                "run_path": "/gradio_api/run/generate_audio",
                "requires_prompt_audio": True,
                "prompt_audio_keys": ["prompt"],
                "data_spec": [{"kind": "text"}, {"kind": "file", "key": "prompt_wav", "required": True}],
            },
            "prompt_audio_keys",
        )

    def test_rejects_dashscope_multimodal_without_api_key_env(self):
        self.assert_invalid(
            {
                "url": "https://dashscope.aliyuncs.com/api/v1/services/aigc/multimodal-generation/generation",
                "timeout_ms": 5000,
                "backend": "alibaba",
                "protocol": "http",
                "api_format": "dashscope_multimodal",
                "model": "qwen3-tts-instruct-flash",
            },
            "api_key_env",
        )

    def test_accepts_default_resource_config(self):
        config = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        resolver = ResourceResolver(self.write_config(config["resources"]["tts"]["items"]["modelscope-fun-cosyvoice3-demo"]))

        client = TtsClient(resolver)

        self.assertEqual(client.endpoint.options["api_format"], "gradio_tts")
        self.assertEqual(client.endpoint.options["prompt_audio_keys"], ["prompt_wav_upload", "prompt_wav_record"])

    def test_all_default_tts_resources_validate(self):
        config = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        items = config["resources"]["tts"]["items"]

        for resource_id in items:
            with self.subTest(resource_id=resource_id):
                TtsClient(ResourceResolver(ROOT / "configs" / "resources.json"), resource_id=resource_id)


if __name__ == "__main__":
    unittest.main()
