from __future__ import annotations

import unittest

from cloud_new.pipeline import route_pre_agent_text


class PreAgentRouterTests(unittest.TestCase):
    def test_empty_text_is_ignored(self) -> None:
        for text in ["", "   ", "\n\t"]:
            with self.subTest(text=text):
                result = route_pre_agent_text(text)

                self.assertIs(result.should_call_agent, False)
                self.assertEqual(result.intent_type, "empty")
                self.assertEqual(result.user_text, "")
                self.assertEqual(result.reason, "empty_text")

    def test_cancel_texts_are_control_only(self) -> None:
        for text in ["取消", "停止", "停下", "暂停", "别说了", "不要说了", "够了", "不用了", "算了", "stop", "cancel", "STOP", "Cancel"]:
            with self.subTest(text=text):
                result = route_pre_agent_text(text)

                self.assertIs(result.should_call_agent, False)
                self.assertEqual(result.intent_type, "stop")
                self.assertEqual(result.reason, "cancel_text")

    def test_device_action_texts_are_control_only(self) -> None:
        expected = {
            "下一首": "next",
            "上一首": "previous",
            "小声点": "volume_down",
            "大声点": "volume_up",
        }

        for text, action in expected.items():
            with self.subTest(text=text):
                result = route_pre_agent_text(text)

                self.assertIs(result.should_call_agent, False)
                self.assertEqual(result.intent_type, "device_action")
                self.assertEqual(result.device_action_hint, action)

    def test_normal_text_goes_to_agent(self) -> None:
        result = route_pre_agent_text("  你好，小智  ")

        self.assertIs(result.should_call_agent, True)
        self.assertEqual(result.intent_type, "normal")
        self.assertEqual(result.user_text, "你好，小智")
        self.assertIsNone(result.reason)

    def test_contains_cancel_word_does_not_short_circuit(self) -> None:
        for text in ["不是让你停下", "别停下，继续", "等会儿再停下", "我不是要暂停"]:
            with self.subTest(text=text):
                result = route_pre_agent_text(text)

                self.assertIs(result.should_call_agent, True)

    def test_feedback_text_enters_agent_with_hint(self) -> None:
        result = route_pre_agent_text("以后回答短一点")

        self.assertIs(result.should_call_agent, True)
        self.assertIsNotNone(result.agent_hint)


if __name__ == "__main__":
    unittest.main()
