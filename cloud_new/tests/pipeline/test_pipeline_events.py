from __future__ import annotations

import unittest
from dataclasses import fields

from cloud_new.pipeline import ErrorEvent, SessionEvent


class SessionEventsTests(unittest.TestCase):
    def test_session_event_uses_string_event_type_and_data(self) -> None:
        event = SessionEvent(
            event_type="device_control",
            device_id="dev",
            session_id="sess",
            turn_id="turn",
            trace_id="trace",
            data={"text": "hello"},
        )

        self.assertEqual(event.event_type, "device_control")
        self.assertEqual(event.device_id, "dev")
        self.assertEqual(event.session_id, "sess")
        self.assertEqual(event.turn_id, "turn")
        self.assertEqual(event.trace_id, "trace")
        self.assertEqual(event.data, {"text": "hello"})

    def test_data_defaults_to_empty_dict(self) -> None:
        event = SessionEvent(event_type="session_started", device_id="dev", session_id="sess")

        self.assertEqual(event.data, {})

    def test_session_event_has_no_legacy_payload_or_factory_api(self) -> None:
        self.assertFalse(hasattr(SessionEvent, "create"))
        self.assertFalse(hasattr(SessionEvent, "payload"))

    def test_error_event_matches_session_boundary_shape(self) -> None:
        error = ErrorEvent(device_id="dev", code="asr_failed", message="ASR failed")

        self.assertEqual(error.code, "asr_failed")
        self.assertEqual(error.message, "ASR failed")
        self.assertIsNone(error.session_id)
        self.assertIsNone(error.turn_id)

    def test_events_do_not_expose_internal_identity_or_state_fields(self) -> None:
        checked_types = [SessionEvent, ErrorEvent]

        for checked_type in checked_types:
            with self.subTest(checked_type=checked_type):
                names = {field.name for field in fields(checked_type)}
                self.assertNotIn("agent_session_key", names)
                self.assertNotIn("device_state_hint", names)
                self.assertNotIn("cloud_state", names)
                self.assertNotIn("recoverable", names)


if __name__ == "__main__":
    unittest.main()
