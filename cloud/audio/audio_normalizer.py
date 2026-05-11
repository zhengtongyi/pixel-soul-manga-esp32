from __future__ import annotations

import shutil
import subprocess
import tempfile
import wave
from dataclasses import dataclass
from pathlib import Path
from typing import Any
from urllib import request


@dataclass(frozen=True)
class TargetPcmFormat:
    sample_rate: int = 16000
    channels: int = 1
    bits_per_sample: int = 16
    encoding: str = "pcm_s16le"
    endian: str = "little"


@dataclass(frozen=True)
class NormalizedAudio:
    original_path: Path
    pcm_path: Path
    pcm_bytes: bytes
    audio_format: str
    sample_rate: int
    channels: int
    bits_per_sample: int
    endian: str
    bytes: int
    duration_ms: int

    def metadata(self) -> dict[str, Any]:
        return {
            "audio_format": self.audio_format,
            "sample_rate": self.sample_rate,
            "channels": self.channels,
            "bits_per_sample": self.bits_per_sample,
            "endian": self.endian,
            "bytes": self.bytes,
            "duration_ms": self.duration_ms,
        }


def normalize_to_pcm_s16le(
    input_ref: str | Path,
    output_path: str | Path,
    *,
    original_output_path: str | Path | None = None,
    target: TargetPcmFormat = TargetPcmFormat(),
    timeout_seconds: int = 120,
) -> NormalizedAudio:
    output = Path(output_path)
    output.parent.mkdir(parents=True, exist_ok=True)

    original_path = _materialize_input(input_ref, original_output_path)
    if str(input_ref).startswith("mock://"):
        _write_mock_pcm(output, target)
    else:
        cmd = [
            "ffmpeg",
            "-y",
            "-i",
            str(original_path),
            "-ac",
            str(target.channels),
            "-ar",
            str(target.sample_rate),
            "-f",
            "s16le",
            "-acodec",
            "pcm_s16le",
            str(output),
        ]
        try:
            subprocess.run(
                cmd,
                check=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                timeout=timeout_seconds,
            )
        except FileNotFoundError as exc:
            raise RuntimeError("ffmpeg not found for audio normalization") from exc
        except subprocess.CalledProcessError as exc:
            stderr = exc.stderr.decode("utf-8", errors="replace") if exc.stderr else ""
            raise RuntimeError(f"ffmpeg audio normalization failed: {stderr[:500]}") from exc

    pcm_bytes = output.read_bytes()
    frame_align = (target.bits_per_sample // 8) * target.channels
    if frame_align <= 0 or len(pcm_bytes) % frame_align != 0:
        raise RuntimeError("audio_invalid_alignment")
    sample_count = len(pcm_bytes) // frame_align
    duration_ms = int(sample_count * 1000 / target.sample_rate)
    return NormalizedAudio(
        original_path=original_path,
        pcm_path=output,
        pcm_bytes=pcm_bytes,
        audio_format=target.encoding,
        sample_rate=target.sample_rate,
        channels=target.channels,
        bits_per_sample=target.bits_per_sample,
        endian=target.endian,
        bytes=len(pcm_bytes),
        duration_ms=duration_ms,
    )


def _materialize_input(input_ref: str | Path, original_output_path: str | Path | None) -> Path:
    value = str(input_ref)
    target = Path(original_output_path) if original_output_path is not None else None
    if target is None:
        suffix = ".wav" if not value.startswith("mock://") else "_mock.wav"
        handle = tempfile.NamedTemporaryFile(prefix="pixel_soul_tts_", suffix=suffix, delete=False)
        target = Path(handle.name)
        handle.close()
    target.parent.mkdir(parents=True, exist_ok=True)

    if value.startswith("mock://"):
        _write_mock_wav(target)
        return target
    if value.startswith(("http://", "https://")):
        with request.urlopen(value, timeout=120) as response:
            target.write_bytes(response.read())
        return target
    if value.startswith("file://"):
        source = Path(value[7:])
    else:
        source = Path(value)
    if not source.is_file():
        raise RuntimeError(f"TTS audio file not found: {input_ref}")
    if source.resolve() != target.resolve():
        shutil.copyfile(source, target)
    return target


def _write_mock_wav(path: Path) -> None:
    with wave.open(str(path), "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(16000)
        audio.writeframes(b"\x00\x00" * 1600)


def _write_mock_pcm(path: Path, target: TargetPcmFormat) -> None:
    frame_align = (target.bits_per_sample // 8) * target.channels
    path.write_bytes(b"\x00" * frame_align * int(target.sample_rate * 0.1))
