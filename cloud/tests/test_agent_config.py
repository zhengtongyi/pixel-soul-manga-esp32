import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client import ResourceConfigError, ResourceResolver
from clients.agent_client.config import validate_agent_endpoint


class AgentConfigTest(unittest.TestCase):
    def write_config(self, resource):
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump({"resources": {"agent": {"default": "test-agent", "items": {"test-agent": resource}}}}, tmp)
        return Path(tmp.name)

    def assert_invalid(self, resource, message):
        resolver = ResourceResolver(self.write_config(resource))
        with self.assertRaisesRegex(ResourceConfigError, message):
            validate_agent_endpoint(resolver.resolve("agent"))

    def test_rejects_unknown_backend(self):
        self.assert_invalid(
            {
                "url": "https://example.test/v1/agent/run",
                "timeout_ms": 5000,
                "backend": "custom-agent",
                "protocol": "http",
            },
            "unsupported Agent backend",
        )

    def test_rejects_http_agent_without_http_url(self):
        self.assert_invalid(
            {
                "url": "mock://agent/run",
                "timeout_ms": 5000,
                "backend": "hermes",
                "protocol": "http",
            },
            "url must start",
        )

    def test_rejects_mock_agent_without_mock_url(self):
        self.assert_invalid(
            {
                "url": "https://example.test/v1/agent/run",
                "timeout_ms": 5000,
                "backend": "mock",
                "protocol": "http",
            },
            "mock://",
        )

    def test_all_default_agent_resources_validate(self):
        resolver = ResourceResolver(ROOT / "configs" / "resources.json")
        config = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        items = config["resources"]["agent"]["items"]

        for resource_id in items:
            with self.subTest(resource_id=resource_id):
                validate_agent_endpoint(resolver.resolve("agent", resource_id))

    def test_default_hermes_profiles_are_declared(self):
        resolver = ResourceResolver(ROOT / "configs" / "resources.json")
        expected = {
            "hermes-qwen-bailian": ("qwen35-bailian", 8643, "qwen3.5-flash"),
            "hermes-gemini-cliproxy": ("gemini25-cliproxy", 8644, "gemini-2.5-flash"),
            "hermes-deepseek-v4-flash": ("deepseek-v4-flash", 8645, "deepseek-v4-flash"),
            "hermes-modelscope-qwen-coder": (
                "modelscope-qwen-coder",
                8646,
                "Qwen/Qwen3-Coder-30B-A3B-Instruct",
            ),
        }

        for resource_id, (profile, port, model) in expected.items():
            with self.subTest(resource_id=resource_id):
                endpoint = resolver.resolve("agent", resource_id)
                validate_agent_endpoint(endpoint)
                self.assertEqual(endpoint.model, model)
                self.assertEqual(endpoint.options["hermes"], {"profile": profile, "port": port})
                self.assertEqual(endpoint.options["llm"]["model"], model)


if __name__ == "__main__":
    unittest.main()
