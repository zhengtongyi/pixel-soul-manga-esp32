from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any

from .types import SessionState


@dataclass(frozen=True)
class IntentPrecheckResult:
    intent_type: str
    should_call_agent: bool
    reply_text: str = ""
    session_state: str | None = None
    device_action_hint: str | None = None
    metadata: dict[str, Any] | None = None

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


STOP_COMMANDS = (
    "停下",
    "暂停",
    "停止",
    "别说了",
    "够了",
    "不用了",
    "算了",
    "闭嘴",
    "安静",
    "stop",
)

FEEDBACK_HINTS = (
    "以后回答短一点",
    "你太吵了",
    "我不喜欢你一直追问",
    "你刚刚说太多了",
    "别那么啰嗦",
)


def precheck_intent(text: str, *, session_state: str | None = None) -> IntentPrecheckResult:
    normalized = _normalize(text)
    if not normalized:
        return IntentPrecheckResult(
            "asr_empty",
            False,
            reply_text="没听清，可以再说一次吗？",
            session_state=session_state,
        )

    if _contains_any(normalized, _normalized_set(("你好小智", "你好像素魂", "小智小智"))):
        return IntentPrecheckResult(
            "repeated_wake",
            False,
            reply_text="我在。",
            session_state=SessionState.LISTENING,
            device_action_hint="listen",
        )

    # v0.4: control words are exact-match only. Contains-match causes false positives.
    if normalized in _normalized_set(STOP_COMMANDS):
        return IntentPrecheckResult(
            "stop_control",
            False,
            reply_text="好。",
            session_state=SessionState.IDLE,
            device_action_hint="stop_playback",
        )

    # v0.4: preference/negative feedback goes to Agent, only with a hint.
    if _contains_any(normalized, _normalized_set(FEEDBACK_HINTS)):
        return IntentPrecheckResult(
            "normal_user_request",
            True,
            session_state=session_state,
            metadata={"possible_feedback": True},
        )

    if _contains_any(normalized, _normalized_set(("小声", "声音小", "降低音量", "音量低", "quiet"))):
        return IntentPrecheckResult(
            "volume_control",
            False,
            reply_text="我小声一点。",
            session_state=session_state or SessionState.LISTENING,
            device_action_hint="lower_volume",
        )

    return IntentPrecheckResult("normal_user_request", True, session_state=session_state)


def _normalize(text: str) -> str:
    return "".join(str(text or "").lower().split()).replace("，", "").replace("。", "").replace("！", "").replace("？", "")


def _contains_any(text: str, needles: tuple[str, ...]) -> bool:
    return any(needle in text for needle in needles)


def _normalized_set(values: tuple[str, ...]) -> tuple[str, ...]:
    return tuple(_normalize(value) for value in values)
