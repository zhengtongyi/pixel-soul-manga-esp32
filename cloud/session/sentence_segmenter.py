from __future__ import annotations

import re


DEFAULT_MAX_CHARS = 24
HARD_MAX_CHARS = 32
_SENTENCE_RE = re.compile(r"(.+?[。！？!?])", re.S)
_SOFT_CUT_RE = re.compile(r"^(.{1,%d}[，,、；;：:\s])" % DEFAULT_MAX_CHARS, re.S)


def split_sentences(text: str, *, max_chars: int = DEFAULT_MAX_CHARS, hard_max_chars: int = HARD_MAX_CHARS) -> list[str]:
    value = str(text or "").strip()
    if not value:
        return []
    parts: list[str] = []
    buffer = value
    while buffer:
        sentences, buffer = consume_complete_sentences(buffer, max_chars=max_chars, hard_max_chars=hard_max_chars)
        if sentences:
            parts.extend(sentences)
            continue
        if buffer:
            parts.append(buffer.strip())
            break
    return [part for part in parts if part]


def consume_complete_sentences(
    buffer: str,
    *,
    max_chars: int = DEFAULT_MAX_CHARS,
    hard_max_chars: int = HARD_MAX_CHARS,
) -> tuple[list[str], str]:
    value = str(buffer or "")
    sentences: list[str] = []
    end = 0
    for match in _SENTENCE_RE.finditer(value):
        sentence = match.group(1).strip()
        if sentence:
            sentences.extend(_split_long_sentence(sentence, max_chars=max_chars, hard_max_chars=hard_max_chars))
        end = match.end()

    remainder = value[end:]
    if not sentences and len(remainder) >= max_chars:
        cut = _soft_or_hard_cut(remainder, max_chars=max_chars, hard_max_chars=hard_max_chars)
        if cut > 0:
            return [remainder[:cut].strip()], remainder[cut:]

    return sentences, remainder


def _split_long_sentence(sentence: str, *, max_chars: int, hard_max_chars: int) -> list[str]:
    value = sentence.strip()
    parts: list[str] = []
    while len(value) > hard_max_chars:
        cut = _soft_or_hard_cut(value, max_chars=max_chars, hard_max_chars=hard_max_chars)
        parts.append(value[:cut].strip())
        value = value[cut:].strip()
    if value:
        parts.append(value)
    return parts


def _soft_or_hard_cut(text: str, *, max_chars: int, hard_max_chars: int) -> int:
    window = text[:hard_max_chars]
    match = _SOFT_CUT_RE.match(window)
    if match:
        return len(match.group(1))
    return min(len(text), hard_max_chars)
