from __future__ import annotations

import asyncio
import os
import unittest

from cloud_new.clients.agent_client import (
    AgentRequest,
    AgentRequestMetadata,
    create_agent_client_from_config_file,
    load_agent_client_config,
)


REAL_SMOKE_ENV = "PIXEL_SOUL_AGENT_REAL_SMOKE"


class AgentClientRealSmokeTests(unittest.TestCase):
    def setUp(self) -> None:
        if os.environ.get(REAL_SMOKE_ENV) != "1":
            self.skipTest(f"set {REAL_SMOKE_ENV}=1 to run real Agent smoke")

    def test_real_agent_run_returns_non_empty_reply(self) -> None:
        config = load_agent_client_config()
        if config.provider.strip().lower() in {"mock", "mock_agent", "mock-agent"}:
            self.skipTest("Agent config must use a real provider")

        client = create_agent_client_from_config_file()
        try:
            result = asyncio.run(client.run(real_request()))
        finally:
            close_result = client.close()
            if hasattr(close_result, "__await__"):
                asyncio.run(close_result)

        self.assertTrue(result.reply_text.strip())
        self.assertEqual(result.provider_info.provider, config.provider)

    def test_real_agent_stream_returns_delta_and_done(self) -> None:
        config = load_agent_client_config()
        if config.provider.strip().lower() in {"mock", "mock_agent", "mock-agent"}:
            self.skipTest("Agent config must use a real provider")
        if config.streaming is False:
            self.skipTest("Agent config streaming is disabled")

        client = create_agent_client_from_config_file()
        try:
            events = asyncio.run(collect_stream(client.stream(real_request(trace_id="agent-real-stream"))))
        finally:
            close_result = client.close()
            if hasattr(close_result, "__await__"):
                asyncio.run(close_result)

        deltas = [event.delta for event in events if event.event_type == "delta" and event.delta]
        self.assertGreater(len(deltas), 0)
        self.assertEqual(events[-1].event_type, "done")
        self.assertTrue((events[-1].full_text or "").strip())


def real_request(*, trace_id: str = "agent-real-run") -> AgentRequest:
    return AgentRequest(
        user_text="请用一句中文简短回复：你好。",
        metadata=AgentRequestMetadata(
            device_id="agent-smoke-device",
            session_id="agent-smoke-session",
            turn_id="agent-smoke-turn",
            agent_session_key="agent-smoke-session-key",
            trace_id=trace_id,
        ),
        timeout_s=120,
    )


async def collect_stream(stream) -> list[object]:
    return [event async for event in stream]


if __name__ == "__main__":
    unittest.main()
