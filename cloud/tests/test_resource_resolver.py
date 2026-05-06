import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client import ResourceConfigError, ResourceNotFoundError, ResourceResolver


class ResourceResolverTest(unittest.TestCase):
    def write_config(self, config):
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump(config, tmp)
        return Path(tmp.name)

    def test_resolves_default_resource(self):
        path = self.write_config({
            "resources": {
                "agent": {
                    "default": "mock-agent",
                    "items": {
                        "mock-agent": {
                            "url": "http://example.test/agent",
                            "timeout_ms": 5000,
                            "backend": "mock",
                            "protocol": "http",
                            "model": "qwen3.6-flash",
                            "header_name": "header-value",
                        }
                    },
                }
            }
        })

        endpoint = ResourceResolver(path).resolve("agent")

        self.assertEqual(endpoint.resource_type, "agent")
        self.assertEqual(endpoint.resource_id, "mock-agent")
        self.assertEqual(endpoint.url, "http://example.test/agent")
        self.assertEqual(endpoint.timeout_ms, 5000)
        self.assertEqual(endpoint.backend, "mock")
        self.assertEqual(endpoint.protocol, "http")
        self.assertEqual(endpoint.model, "qwen3.6-flash")
        self.assertEqual(endpoint.options, {"header_name": "header-value"})

    def test_preserves_hermes_profile_and_llm_metadata_options(self):
        path = self.write_config({
            "resources": {
                "agent": {
                    "default": "hermes-gemini-cliproxy",
                    "items": {
                        "hermes-gemini-cliproxy": {
                            "url": "http://127.0.0.1:8644/v1/chat/completions",
                            "timeout_ms": 120000,
                            "backend": "hermes",
                            "protocol": "http",
                            "model": "gemini-2.5-flash",
                            "api_format": "openai_chat",
                            "api_key_env": "API_SERVER_KEY",
                            "hermes": {"profile": "gemini25-cliproxy", "port": 8644},
                            "llm": {"model": "gemini-2.5-flash", "provider": "cliproxyapi"},
                        }
                    },
                }
            }
        })

        endpoint = ResourceResolver(path).resolve("agent")

        self.assertEqual(endpoint.model, "gemini-2.5-flash")
        self.assertEqual(endpoint.options["api_format"], "openai_chat")
        self.assertEqual(endpoint.options["api_key_env"], "API_SERVER_KEY")
        self.assertEqual(endpoint.options["hermes"], {"profile": "gemini25-cliproxy", "port": 8644})
        self.assertEqual(endpoint.options["llm"], {"model": "gemini-2.5-flash", "provider": "cliproxyapi"})

    def test_resolves_explicit_resource(self):
        path = self.write_config({
            "resources": {
                "agent": {
                    "default": "mock-agent",
                    "items": {
                        "mock-agent": {"url": "http://example.test/mock", "timeout_ms": 5000},
                        "hermes": {"url": "http://example.test/hermes", "timeout_ms": 120000},
                    },
                }
            }
        })

        endpoint = ResourceResolver(path).resolve("agent", "hermes")

        self.assertEqual(endpoint.resource_id, "hermes")
        self.assertEqual(endpoint.url, "http://example.test/hermes")
        self.assertEqual(endpoint.timeout_ms, 120000)

    def test_missing_resource_type_raises_not_found(self):
        path = self.write_config({"resources": {}})

        with self.assertRaises(ResourceNotFoundError):
            ResourceResolver(path).resolve("agent")

    def test_missing_resource_id_raises_not_found(self):
        path = self.write_config({
            "resources": {
                "agent": {
                    "default": "mock-agent",
                    "items": {},
                }
            }
        })

        with self.assertRaises(ResourceNotFoundError):
            ResourceResolver(path).resolve("agent")

    def test_missing_url_raises_config_error(self):
        path = self.write_config({
            "resources": {
                "agent": {
                    "default": "mock-agent",
                    "items": {"mock-agent": {"timeout_ms": 5000}},
                }
            }
        })

        with self.assertRaises(ResourceConfigError):
            ResourceResolver(path).resolve("agent")

    def test_invalid_timeout_raises_config_error(self):
        path = self.write_config({
            "resources": {
                "agent": {
                    "default": "mock-agent",
                    "items": {"mock-agent": {"url": "http://example.test/agent", "timeout_ms": 0}},
                }
            }
        })

        with self.assertRaises(ResourceConfigError):
            ResourceResolver(path).resolve("agent")


if __name__ == "__main__":
    unittest.main()
