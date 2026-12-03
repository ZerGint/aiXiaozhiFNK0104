"""Video converter for the ESP32-P4 4.3" video player.

The device plays AVI files with an MJPEG video stream (decoded by the P4's
hardware JPEG engine) and 16-bit PCM audio, from /sdcard/video.  This module
converts any video that ffmpeg can read into that format.
"""

from __future__ import annotations

import os
import re
import subprocess
import threading
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

OUTPUT_DIR_NAME = "ConvertedVideo"
# The device's hardware JPEG decoder needs sizes divisible by 16.  The player
# scales frames to its window or to the full screen (800x480) in hardware, so a
# frame near the screen size looks sharp in full screen.
SIZE_STEP = 16
FPS = 25  # used when the source rate is unknown
MAX_FPS = 30  # the player decodes and shows 30 frames/s with room to spare

# Frame rate choices for the window: None keeps the source rate (up to MAX_FPS).
FPS_CHOICES = (
    ("Авто: как в исходнике, не больше 30", None),
    ("25 кадров/с", 25.0),
    ("30 кадров/с", 30.0),
)
DEFAULT_FPS_CHOICE = FPS_CHOICES[0]


def target_fps(info: "SourceInfo", choice: float | None) -> float:
    """Frame rate of the converted file."""
    if choice is not None:
        return choice
    source = info.fps if info.fps and 5.0 <= info.fps <= 240.0 else float(FPS)
    return round(min(float(MAX_FPS), source), 3)


@dataclass(frozen=True)
class Preset:
    key: str
    title: str
    max_width: int
    max_height: int


PRESETS = (
    Preset("high", "До 800×448 (чёткий полный экран)", 800, 448),
    Preset("medium", "До 640×352", 640, 352),
    Preset("standard", "До 512×288 (мягче в полном экране)", 512, 288),
)
DEFAULT_PRESET = PRESETS[0]

# JPEG compression of every frame (ffmpeg mjpeg -q:v: 2 best .. 31 worst). Each frame is a
# separate picture, so this is the main lever on the file size: about 1.8 GB per hour at 4,
# 1.2 GB at 8 and 0.9 GB at 12 for 800x448.
QUALITY_CHOICES = (
    ("Высокое (q4, самый большой файл)", 4),
    ("Среднее (q8, файл примерно на 40% меньше)", 8),
    ("Низкое (q12, самый маленький файл)", 12),
)
DEFAULT_QUALITY_CHOICE = QUALITY_CHOICES[1]
AUDIO_RATE = 24000  # the device plays mono at its codec rate (24 kHz)
MAX_NAME_LENGTH = 48  # the player keeps names up to 63 characters

VIDEO_FILETYPES = (
    ("Видео", "*.mp4 *.mkv *.avi *.mov *.webm *.m4v *.wmv *.flv *.mpg *.mpeg *.ts *.3gp"),
    ("Все файлы", "*.*"),
)

_CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


@dataclass(frozen=True)
class SourceInfo:
    duration: float | None
    width: int | None
    height: int | None
    has_audio: bool
    fps: float | None = None


def output_dir(bridge_dir: Path) -> Path:
    return bridge_dir / OUTPUT_DIR_NAME


def unique_output_path(directory: Path, source: Path) -> Path:
    """AVI path in |directory|, never overwriting an earlier conversion."""
    stem = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", source.stem).strip(" .") or "video"
    stem = stem[:MAX_NAME_LENGTH].rstrip(" .") or "video"
    candidate = directory / f"{stem}.avi"
    counter = 2
    while candidate.exists():
        candidate = directory / f"{stem}_{counter}.avi"
        counter += 1
    return candidate


def probe(ffmpeg: str, source: Path) -> SourceInfo:
    """Reads duration, frame size and the presence of audio from `ffmpeg -i`."""
    completed = subprocess.run(
        [ffmpeg, "-hide_banner", "-nostdin", "-i", str(source)],
        capture_output=True,
        creationflags=_CREATE_NO_WINDOW,
        timeout=60,
    )
    text = completed.stderr.decode("utf-8", errors="replace")
    duration = None
    match = re.search(r"Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)", text)
    if match:
        hours, minutes, seconds = match.groups()
        duration = int(hours) * 3600 + int(minutes) * 60 + float(seconds)
    width = height = None
    fps = None
    for line in text.splitlines():
        if "Video:" in line:
            size = re.search(r"[\s,](\d{2,5})x(\d{2,5})[\s,\[]", line)
            if size:
                width, height = int(size.group(1)), int(size.group(2))
            rate = re.search(r"([\d.]+)\s*fps", line)
            if rate:
                fps = float(rate.group(1))
            break
    return SourceInfo(duration, width, height, "Audio:" in text, fps)


def build_command(
    ffmpeg: str,
    source: Path,
    target: Path,
    has_audio: bool,
    preset: Preset = DEFAULT_PRESET,
    fps: float = float(FPS),
    quality: int = DEFAULT_QUALITY_CHOICE[1],
) -> list[str]:
    video_filter = (
        f"fps={fps:g},"
        f"scale=w={preset.max_width}:h={preset.max_height}:force_original_aspect_ratio=decrease:"
        f"force_divisible_by={SIZE_STEP}:flags=lanczos,"
        "setsar=1,format=yuvj420p"
    )
    command = [
        ffmpeg, "-y", "-hide_banner", "-nostdin", "-loglevel", "error",
        "-i", str(source),
        "-map", "0:v:0",
    ]
    if has_audio:
        command += ["-map", "0:a:0"]
    command += [
        "-sn", "-dn",
        "-vf", video_filter,
        "-c:v", "mjpeg", "-q:v", str(quality),
    ]
    if has_audio:
        command += ["-c:a", "pcm_s16le", "-ar", str(AUDIO_RATE), "-ac", "1"]
    command += ["-f", "avi", "-progress", "pipe:1", "-nostats", str(target)]
    return command


class Conversion:
    """One ffmpeg run in a background thread.

    |on_progress(fraction)| is called with 0..1 (or -1 when the length is
    unknown); |on_done(ok, message, path)| once at the end.  Both run in the
    worker thread: the caller must hand them over to its own UI thread.
    """

    def __init__(
        self,
        ffmpeg: str,
        source: Path,
        directory: Path,
        info: SourceInfo,
        on_progress: Callable[[float], None],
        on_done: Callable[[bool, str, Path | None], None],
        preset: Preset = DEFAULT_PRESET,
        fps_choice: float | None = None,
        quality: int = DEFAULT_QUALITY_CHOICE[1],
    ) -> None:
        self._ffmpeg = ffmpeg
        self._source = source
        self._directory = directory
        self._info = info
        self._preset = preset
        self._quality = quality
        self._fps = target_fps(info, fps_choice)
        self._on_progress = on_progress
        self._on_done = on_done
        self._process: subprocess.Popen | None = None
        self._cancelled = False
        self._thread = threading.Thread(target=self._run, name="video-convert", daemon=True)

    def start(self) -> None:
        self._thread.start()

    def cancel(self) -> None:
        self._cancelled = True
        process = self._process
        if process is not None and process.poll() is None:
            process.terminate()

    def _run(self) -> None:
        target: Path | None = None
        partial: Path | None = None
        try:
            self._directory.mkdir(parents=True, exist_ok=True)
            target = unique_output_path(self._directory, self._source)
            partial = target.with_name(target.name + ".part")
            command = build_command(
                self._ffmpeg, self._source, partial, self._info.has_audio, self._preset,
                self._fps, self._quality,
            )
            self._process = subprocess.Popen(
                command,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                creationflags=_CREATE_NO_WINDOW,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            stderr_lines: list[str] = []
            threading.Thread(
                target=lambda: stderr_lines.extend(self._process.stderr),  # type: ignore[union-attr]
                daemon=True,
            ).start()
            for line in self._process.stdout:  # type: ignore[union-attr]
                if line.startswith("out_time_us=") or line.startswith("out_time_ms="):
                    try:
                        # Both keys carry microseconds in current ffmpeg builds.
                        seconds = int(line.split("=", 1)[1]) / 1_000_000
                    except ValueError:
                        continue
                    if self._info.duration:
                        self._on_progress(max(0.0, min(0.99, seconds / self._info.duration)))
                    else:
                        self._on_progress(-1.0)
            code = self._process.wait()
            if self._cancelled:
                self._remove(partial)
                self._on_done(False, "Конвертация отменена", None)
                return
            if code != 0 or not partial.is_file() or partial.stat().st_size == 0:
                self._remove(partial)
                detail = "".join(stderr_lines).strip().splitlines()
                message = detail[-1] if detail else f"ffmpeg завершился с кодом {code}"
                self._on_done(False, f"Ошибка конвертации: {message}", None)
                return
            os.replace(partial, target)
            self._on_progress(1.0)
            self._on_done(True, "Готово", target)
        except Exception as error:  # pragma: no cover - reported to the user
            if partial is not None:
                self._remove(partial)
            self._on_done(False, f"Ошибка: {error}", None)

    @staticmethod
    def _remove(path: Path | None) -> None:
        try:
            if path is not None and path.exists():
                path.unlink()
        except OSError:
            pass
