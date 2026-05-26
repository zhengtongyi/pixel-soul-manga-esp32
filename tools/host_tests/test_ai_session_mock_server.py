import json
import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import ai_session_mock_server  # noqa: E402


class FakeWebSocket:
    def __init__(self):
        self.sent = []
        self.closed = False

    async def send(self, payload):
        self.sent.append(payload)

    async def close(self):
        self.closed = True


class AiSessionMockServerTests(unittest.IsolatedAsyncioTestCase):
    async def test_session_close_missing_session_id_reports_mismatch(self):
        websocket = FakeWebSocket()

        closed = await ai_session_mock_server.handle_session_close(
            websocket, {"type": "session_close"}, "sess_test"
        )

        self.assertFalse(closed)
        self.assertFalse(websocket.closed)
        self.assertEqual(len(websocket.sent), 1)
        payload = json.loads(websocket.sent[0])
        self.assertEqual(payload["type"], "error")
        self.assertEqual(payload["code"], "session_id_mismatch")
        self.assertEqual(payload["scope"], "session")
        self.assertEqual(payload["session_id"], "sess_test")

    async def test_session_close_empty_session_id_reports_mismatch(self):
        websocket = FakeWebSocket()

        closed = await ai_session_mock_server.handle_session_close(
            websocket, {"type": "session_close", "session_id": ""}, "sess_test"
        )

        self.assertFalse(closed)
        self.assertFalse(websocket.closed)
        payload = json.loads(websocket.sent[0])
        self.assertEqual(payload["code"], "session_id_mismatch")

    async def test_session_close_wrong_session_id_reports_mismatch(self):
        websocket = FakeWebSocket()

        closed = await ai_session_mock_server.handle_session_close(
            websocket, {"type": "session_close", "session_id": "other_session"}, "sess_test"
        )

        self.assertFalse(closed)
        self.assertFalse(websocket.closed)
        payload = json.loads(websocket.sent[0])
        self.assertEqual(payload["code"], "session_id_mismatch")

    async def test_session_close_matching_session_id_closes(self):
        websocket = FakeWebSocket()

        closed = await ai_session_mock_server.handle_session_close(
            websocket, {"type": "session_close", "session_id": "sess_test"}, "sess_test"
        )

        self.assertTrue(closed)
        self.assertTrue(websocket.closed)
        self.assertEqual(websocket.sent, [])


if __name__ == "__main__":
    unittest.main()
