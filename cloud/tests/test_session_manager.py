import sys
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client.types import AgentRunResult
from session import SessionManager, SessionTextRequest


class FakeAgentClient:
    def __init__(self):
        self.calls = []

    def run(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        return AgentRunResult("completed", "session ok", [], "mock-log", {"agent_http_ttfb_ms": 123.4, "agent_request_bytes": 256})


class FailingAgentClient:
    def run(self, task, workspace, **kwargs):
        raise RuntimeError("boom")


class BlockingAgentClient:
    def __init__(self):
        self.calls = []
        self.entered = threading.Event()
        self.release = threading.Event()

    def run(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        if task == "block":
            self.entered.set()
            self.release.wait(timeout=2)
        return AgentRunResult("completed", f"ok: {task}", [], "mock-log")


class SessionManagerTest(unittest.TestCase):
    def text_request(self, **overrides):
        values = {
            "task": "hello",
            "workspace": "/workspace/project",
            "user_id": "user-1",
            "device_id": "esp32-001",
            "session_id": "conv-1",
            "model": "qwen3.6-flash",
            "metadata": {"locale": "zh-CN"},
            "timeout_ms": 5000,
        }
        values.update(overrides)
        return SessionTextRequest(**values)

    def test_handle_text_delegates_to_agent_client_with_session_mode(self):
        agent = FakeAgentClient()
        manager = SessionManager(agent)

        response = manager.handle_text(self.text_request())

        self.assertTrue(response["ok"])
        self.assertIsNone(response["error"])
        self.assertTrue(response["trace_id"])
        self.assertEqual(response["data"]["session_id"], "conv-1")
        self.assertEqual(response["data"]["status"], "completed")
        self.assertEqual(response["data"]["summary"], "session ok")
        self.assertEqual(response["data"]["logs_ref"], "mock-log")
        self.assertIn("agent_ms", response["data"]["timing_ms"])
        self.assertEqual(response["data"]["timing_ms"]["agent_http_ttfb_ms"], 123.4)
        self.assertEqual(response["data"]["timing_ms"]["agent_request_bytes"], 256)
        self.assertEqual(agent.calls[0]["task"], "hello")
        self.assertEqual(agent.calls[0]["workspace"], "/workspace/project")
        self.assertEqual(agent.calls[0]["mode"], "session")
        self.assertEqual(agent.calls[0]["model"], "qwen3.6-flash")
        self.assertEqual(agent.calls[0]["timeout_ms"], 5000)
        self.assertNotIn("user_id", agent.calls[0])
        self.assertEqual(agent.calls[0]["device_id"], "esp32-001")
        self.assertEqual(agent.calls[0]["session_id"], "conv-1")
        self.assertTrue(agent.calls[0]["agent_session_key"])
        self.assertEqual(agent.calls[0]["metadata"], {"locale": "zh-CN"})

    def test_generates_session_id_when_missing(self):
        agent = FakeAgentClient()
        manager = SessionManager(agent)

        response = manager.handle_text(self.text_request(session_id=None))

        session_id = response["data"]["session_id"]
        self.assertTrue(session_id)
        self.assertEqual(agent.calls[0]["session_id"], session_id)

    def test_preserves_supplied_session_id(self):
        agent = FakeAgentClient()
        manager = SessionManager(agent)

        response = manager.handle_text(self.text_request(session_id="conv-keep"))

        self.assertEqual(response["data"]["session_id"], "conv-keep")
        self.assertEqual(agent.calls[0]["session_id"], "conv-keep")

    def test_validation_error_uses_standard_envelope(self):
        manager = SessionManager(FakeAgentClient())

        response = manager.handle_text(self.text_request(task=""))

        self.assertFalse(response["ok"])
        self.assertIsNone(response["data"])
        self.assertEqual(response["error"]["code"], "INVALID_REQUEST")
        self.assertIn("task", response["error"]["message"])
        self.assertTrue(response["trace_id"])

    def test_agent_exception_uses_error_envelope(self):
        manager = SessionManager(FailingAgentClient())

        response = manager.handle_text(self.text_request())

        self.assertFalse(response["ok"])
        self.assertIsNone(response["data"])
        self.assertEqual(response["error"]["code"], "AGENT_RUN_FAILED")
        self.assertEqual(response["error"]["message"], "boom")
        self.assertTrue(response["trace_id"])

    def test_same_device_auto_cancels_old_task(self):
        """New request on same device cancels old task (option A)."""
        agent = BlockingAgentClient()
        manager = SessionManager(agent, lock_timeout_seconds=0.0)
        holder = {}

        thread = threading.Thread(
            target=lambda: holder.update(response=manager.handle_text(self.text_request(task="block"))),
            daemon=True,
        )
        thread.start()
        self.assertTrue(agent.entered.wait(timeout=2))

        # New request auto-cancels old task
        response = manager.handle_text(self.text_request(task="second"))

        # Old task's lock still held during HTTP call, so new request gets DEVICE_BUSY
        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["code"], "DEVICE_BUSY")

        # Old task finishes, sees cancel flag, returns cancelled
        agent.release.set()
        thread.join(timeout=2)
        self.assertTrue(holder["response"]["ok"])
        self.assertEqual(holder["response"]["data"]["status"], "cancelled")

    def test_different_devices_run_independently(self):
        agent = BlockingAgentClient()
        manager = SessionManager(agent, lock_timeout_seconds=0.0)
        holder = {}

        thread = threading.Thread(
            target=lambda: holder.update(response=manager.handle_text(self.text_request(task="block"))),
            daemon=True,
        )
        thread.start()
        self.assertTrue(agent.entered.wait(timeout=2))

        response = manager.handle_text(self.text_request(task="second", device_id="esp32-002"))

        self.assertTrue(response["ok"])
        self.assertEqual(response["data"]["summary"], "ok: second")
        agent.release.set()
        thread.join(timeout=2)
        self.assertTrue(holder["response"]["ok"])

    def test_cleanup_idle_removes_old_sessions(self):
        manager = SessionManager(FakeAgentClient(), idle_ttl_seconds=1)
        response = manager.handle_text(self.text_request())
        self.assertTrue(response["ok"])

        manager._device_sessions["esp32-001"].last_active_at -= 1000

        removed = manager.cleanup_idle()

        self.assertEqual(removed, 1)
        self.assertEqual(manager._device_sessions, {})

    def test_cancel_device_returns_false_for_unknown(self):
        manager = SessionManager(FakeAgentClient())
        self.assertFalse(manager.cancel_device("unknown-device"))

    def test_device_status_returns_device_status(self):
        manager = SessionManager(FakeAgentClient())
        self.assertEqual(manager.device_status("unknown"), "unknown")

        manager.handle_text(self.text_request())

        self.assertEqual(manager.device_status("esp32-001"), "completed")


if __name__ == "__main__":
    unittest.main()
