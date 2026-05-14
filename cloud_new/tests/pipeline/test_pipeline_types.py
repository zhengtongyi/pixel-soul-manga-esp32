from __future__ import annotations

import hashlib
import unittest
from dataclasses import fields

from cloud_new.pipeline import (
    AudioTurnInput,
    AudioUploadInfo,
    DeviceSessionInfo,
    SessionStartRequest,
    derive_agent_session_key,
    new_session_id,
    new_turn_id,
)


class SessionTypesTests(unittest.TestCase):
    def test_derive_agent_session_key_uses_device_and_session(self) -> None:
        key = derive_agent_session_key("dev", "sess")

        self.assertEqual(key, hashlib.sha256("dev:sess".encode("utf-8")).hexdigest())
        self.assertNotEqual(key, derive_agent_session_key("dev-other", "sess"))
        self.assertNotEqual(key, derive_agent_session_key("dev", "sess-other"))

    def test_derive_agent_session_key_rejects_empty_inputs(self) -> None:
        invalid_inputs = [
            ("", "sess"),
            ("   ", "sess"),
            ("dev", ""),
            ("dev", "   "),
        ]

        for device_id, session_id in invalid_inputs:
            with self.subTest(device_id=device_id, session_id=session_id):
                with self.assertRaises(ValueError):
                    derive_agent_session_key(device_id, session_id)

    def test_session_types_keep_expected_defaults(self) -> None:
        upload = AudioUploadInfo(
            audio_format="pcm_s16le",
            sample_rate=16000,
            channels=1,
            bits_per_sample=16,
        )
        audio = AudioTurnInput(audio=b"\x00\x00", upload=upload)
        start = SessionStartRequest()
        info = DeviceSessionInfo(device_id="dev", active_session_id="sess", current_turn_id=None)

        self.assertIs(start.cold_start_warmup, False)
        self.assertIsNone(start.trace_id)
        self.assertEqual(audio.upload.sample_rate, 16000)
        self.assertIsNone(upload.actual_bytes)
        self.assertEqual(info.active_session_id, "sess")

    def test_session_types_do_not_add_identity_or_state_fields(self) -> None:
        checked_types = [
            DeviceSessionInfo,
            SessionStartRequest,
            AudioUploadInfo,
            AudioTurnInput,
        ]

        for checked_type in checked_types:
            with self.subTest(checked_type=checked_type):
                names = {field.name for field in fields(checked_type)}
                self.assertTrue({"user_id", "profile_id", "guest_user_id"}.isdisjoint(names))
                self.assertNotIn("device_state_hint", names)
                self.assertNotIn("cloud_state", names)

    def test_new_ids_are_non_empty_and_unique(self) -> None:
        self.assertNotEqual(new_session_id(), new_session_id())
        self.assertNotEqual(new_turn_id(), new_turn_id())
        self.assertTrue(new_session_id())
        self.assertTrue(new_turn_id())


if __name__ == "__main__":
    unittest.main()
