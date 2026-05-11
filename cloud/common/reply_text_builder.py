from __future__ import annotations

import re
from dataclasses import dataclass


SOFT_REPLY_LIMIT = 100
LLM_REWRITE_TRIGGER = 160
HARD_REPLY_LIMIT = 220

FALLBACK_REPLY = {
    "asr_empty": "没听清，可以再说一次吗？",
    "asr_error": "语音识别失败了，请再试一次。",
    "asr_timeout": "识别有点慢，可以再说一次吗？",
    "agent_error": "我这边暂时有点问题，请稍后再试。",
    "agent_timeout": "我想得有点久了，可以再试一次吗？",
    "tts_error": "我已经生成回复，但语音合成失败了。",
    "timeout": "这次响应有点慢，请再试一次。",
    "invalid_request": "请求信息不完整，请检查后再试。",
    "device_busy": "我还在处理上一句话，请稍等一下。",
    "resource_missing": "云端语音资源还没准备好。",
    "unknown_error": "出了点小问题，请稍后再试。",
}


@dataclass(frozen=True)
class ReplyTextBuildResult:
    reply_text: str
    cleaned_text: str
    transform_type: str
    changed: bool
    reason: str
    raw_length: int
    reply_length: int
    llm_rewrite_used: bool


def build_reply_text(agent_raw_text: str | None, *, phase: str = "ok") -> ReplyTextBuildResult:
    raw = agent_raw_text or ""
    if phase != "ok":
        reply = FALLBACK_REPLY.get(phase, FALLBACK_REPLY["unknown_error"])
        return ReplyTextBuildResult(
            reply_text=reply,
            cleaned_text=reply,
            transform_type="fallback",
            changed=True,
            reason=phase,
            raw_length=len(raw),
            reply_length=len(reply),
            llm_rewrite_used=False,
        )

    cleaned = clean_reply_format(raw)
    if not cleaned:
        reply = FALLBACK_REPLY["unknown_error"]
        return ReplyTextBuildResult(
            reply_text=reply,
            cleaned_text="",
            transform_type="fallback",
            changed=True,
            reason="empty_after_clean",
            raw_length=len(raw),
            reply_length=len(reply),
            llm_rewrite_used=False,
        )

    if len(cleaned) > HARD_REPLY_LIMIT:
        reply = "我整理了一下，但内容有点长，可以换个更具体的问题问我哦。"
        return ReplyTextBuildResult(
            reply_text=reply,
            cleaned_text=cleaned,
            transform_type="hard_guard",
            changed=True,
            reason="hard_limit",
            raw_length=len(raw),
            reply_length=len(reply),
            llm_rewrite_used=False,
        )

    reason = "within_limit" if len(cleaned) <= SOFT_REPLY_LIMIT else "soft_over_limit"
    return ReplyTextBuildResult(
        reply_text=cleaned,
        cleaned_text=cleaned,
        transform_type="clean_only",
        changed=cleaned != raw,
        reason=reason,
        raw_length=len(raw),
        reply_length=len(cleaned),
        llm_rewrite_used=False,
    )


def clean_reply_format(text: str) -> str:
    result = text or ""
    result = re.sub(r"<think>.*?</think>", "", result, flags=re.S | re.I)
    result = re.sub(r"```.*?```", "", result, flags=re.S)
    result = re.sub(r"https?://\S+", "", result)
    result = re.sub(r"\b(?:file|mock)://\S+", "", result)
    result = re.sub(r"\b[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b", "", result, flags=re.I)
    result = re.sub(r"\b[0-9a-f]{40,64}\b", "", result, flags=re.I)
    result = re.sub(r"\btool_call\b.*", "", result, flags=re.I)
    result = re.sub(r"[*_`>#\[\]{}]", "", result)
    result = re.sub(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]", "", result)
    result = re.sub(r"[\U0001F300-\U0001FAFF]", "", result)
    result = re.sub(r"[\ufe0e\ufe0f]", "", result)
    result = re.sub(r"\s+", " ", result)
    return result.strip()
