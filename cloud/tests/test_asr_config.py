import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client import ResourceConfigError, ResourceResolver
from clients.asr_client import AsrClient


class AsrConfigTest(unittest.TestCase):
    def write_config(self, resource):
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump({"resources": {"asr": {"default": "test-asr", "items": {"test-asr": resource}}}}, tmp)
        return Path(tmp.name)

    def assert_invalid(self, resource, message):
        with self.assertRaisesRegex(ResourceConfigError, message):
            AsrClient(ResourceResolver(self.write_config(resource)))

    def test_rejects_openai_chat_without_api_key_env(self):
        self.assert_invalid(
            {
                "url": "https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions",
                "timeout_ms": 5000,
                "protocol": "http",
                "model": "qwen3-asr-flash-2026-02-10",
                "api_format": "openai_chat",
            },
            "api_key_env",
        )

    def test_rejects_gradio_asr_without_upload_path(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "protocol": "http",
                "api_format": "gradio_asr",
                "run_path": "/gradio_api/run/asr_inference",
                "data_spec": [{"kind": "file"}],
            },
            "upload_path",
        )

    def test_rejects_gradio_asr_data_type_length_mismatch(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "protocol": "http",
                "api_format": "gradio_asr",
                "upload_path": "/gradio_api/upload",
                "run_path": "/gradio_api/run/asr_inference",
                "data_spec": [{"kind": "file"}, {"kind": "metadata", "key": "hotword", "default": ""}],
                "data_type": ["file"],
            },
            "data_type length",
        )

    def test_rejects_gradio_asr_without_single_file_spec(self):
        self.assert_invalid(
            {
                "url": "https://example.test/",
                "timeout_ms": 5000,
                "protocol": "http",
                "api_format": "gradio_asr",
                "upload_path": "/gradio_api/upload",
                "run_path": "/gradio_api/run/asr_inference",
                "data_spec": [{"kind": "metadata", "key": "hotword", "default": ""}],
            },
            "exactly 1 file",
        )

    def test_all_default_asr_resources_validate(self):
        config = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        items = config["resources"]["asr"]["items"]

        for resource_id in items:
            with self.subTest(resource_id=resource_id):
                AsrClient(ResourceResolver(ROOT / "configs" / "resources.json"), resource_id=resource_id)


if __name__ == "__main__":
    unittest.main()
