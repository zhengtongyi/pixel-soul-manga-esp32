from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

try:
    from .device_api import create_default_app
except ImportError:
    from app.device_api import create_default_app


DEFAULT_AUDIO_T1 = "audio_t1"
DEFAULT_AUDIO_T2 = "audio_t2"
DEFAULT_TEMPLATE = "audio_template"
DEFAULT_PROMPT_TEXT = "你好，小智，咋们明天去哪里玩啊"


def run_real_media_smoke(
    *,
    audio_t1: str | Path = DEFAULT_AUDIO_T1,
    audio_t2: str | Path = DEFAULT_AUDIO_T2,
    audio_template: str | Path = DEFAULT_TEMPLATE,
    output_dir: str | Path | None = None,
) -> dict[str, Any]:
    cloud_root = Path(__file__).resolve().parents[1]
    app = create_default_app(
        workspace=str(cloud_root.parent),
        trace_archive_dir=output_dir or cloud_root / "tests" / "app_test",
    )
    cases = [
        ("audio_t1", _resolve_media_path(audio_t1, "audio_t1.pcm"), ("你好", "小智")),
        ("audio_t2", _resolve_media_path(audio_t2, "audio_t2.pcm"), ("明天", "哪里", "玩")),
    ]
    template_path = _resolve_media_path(audio_template, "audio_template.wav")
    results = []
    for case_name, audio_path, keywords in cases:
        response = app.handle_device_audio(
            audio_ref=str(audio_path),
            metadata={
                "source": "real_media_smoke",
                "device_id": "real-media-smoke",
                "request_id": case_name,
                "audio_format": {
                    "format": "pcm_s16le",
                    "sample_rate": 16000,
                    "channels": 1,
                    "bits_per_sample": 16,
                },
                "reference_wav_path_input": str(template_path),
                "use_prompt_text": True,
                "prompt_text_input": DEFAULT_PROMPT_TEXT,
            },
        )
        data = response.get("data") if isinstance(response.get("data"), dict) else {}
        asr_text = str(data.get("asr_text") or "")
        normalized = _normalize_text(asr_text)
        missing = [keyword for keyword in keywords if keyword not in normalized]
        results.append({
            "case": case_name,
            "ok": bool(response.get("ok")) and not missing,
            "missing_keywords": missing,
            "asr_text": asr_text,
            "trace_dir": data.get("trace_dir"),
            "response": response,
        })
    return {
        "ok": all(item["ok"] for item in results),
        "results": results,
    }


def _normalize_text(text: str) -> str:
    return re.sub(r"\s+", "", text).replace("，", "").replace("。", "").replace(",", "").replace(".", "")


def _resolve_media_path(value: str | Path, filename: str) -> Path:
    text = str(value)
    if text not in {"audio_t1", "audio_t2", "audio_template"}:
        return Path(text)
    candidates = [
        Path("C:/Users/ZTY/Downloads") / filename,
        Path("/mnt/c/Users/ZTY/Downloads") / filename,
    ]
    for path in candidates:
        if path.is_file():
            return path
    return candidates[0]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--audio-t1", default=DEFAULT_AUDIO_T1)
    parser.add_argument("--audio-t2", default=DEFAULT_AUDIO_T2)
    parser.add_argument("--audio-template", default=DEFAULT_TEMPLATE)
    parser.add_argument("--output-dir", default=None)
    args = parser.parse_args()
    result = run_real_media_smoke(
        audio_t1=args.audio_t1,
        audio_t2=args.audio_t2,
        audio_template=args.audio_template,
        output_dir=args.output_dir,
    )
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
