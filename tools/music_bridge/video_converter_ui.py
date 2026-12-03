"""Window of the video converter (opened from the main Music Bridge window)."""

from __future__ import annotations

import os
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from typing import Callable

from tools.music_bridge import video_converter as vc


class VideoConverterWindow:
    def __init__(
        self,
        parent: tk.Tk,
        ffmpeg: str | None,
        bridge_dir: Path,
        download_ffmpeg: Callable[[tk.Misc], None],
    ) -> None:
        self._parent = parent
        self._ffmpeg = ffmpeg
        self._output_dir = vc.output_dir(bridge_dir)
        self._source: Path | None = None
        self._info: vc.SourceInfo | None = None
        self._conversion: vc.Conversion | None = None

        self.window = tk.Toplevel(parent)
        self.window.title("Конвертер видео")
        self.window.geometry("640x370")
        self.window.minsize(560, 340)
        self.window.transient(parent)
        self.window.protocol("WM_DELETE_WINDOW", self._close)

        frame = ttk.Frame(self.window, padding=14)
        frame.pack(fill=tk.BOTH, expand=True)
        ttk.Label(
            frame,
            text="Конвертер видео для устройства",
            font=("Segoe UI", 12, "bold"),
        ).pack(anchor=tk.W)
        ttk.Label(
            frame,
            text="Результат: AVI (MJPEG + звук PCM), размеры кадра кратны 16.",
            foreground="#555",
            wraplength=600,
        ).pack(anchor=tk.W, pady=(2, 10))

        row = ttk.Frame(frame)
        row.pack(fill=tk.X)
        self.path_var = tk.StringVar(value="")
        ttk.Entry(row, textvariable=self.path_var, state="readonly").pack(
            side=tk.LEFT, fill=tk.X, expand=True
        )
        self.choose_button = ttk.Button(row, text="Выбрать файл…", command=self.choose_file)
        self.choose_button.pack(side=tk.LEFT, padx=(8, 0))

        self.info_var = tk.StringVar(value="Файл не выбран")
        ttk.Label(frame, textvariable=self.info_var).pack(anchor=tk.W, pady=(8, 0))

        quality_row = ttk.Frame(frame)
        quality_row.pack(fill=tk.X, pady=(8, 0))
        ttk.Label(quality_row, text="Разрешение:").pack(side=tk.LEFT)
        self.preset_var = tk.StringVar(value=vc.DEFAULT_PRESET.title)
        self.preset_combo = ttk.Combobox(
            quality_row,
            textvariable=self.preset_var,
            values=[preset.title for preset in vc.PRESETS],
            state="readonly",
            width=62,
        )
        self.preset_combo.pack(side=tk.LEFT, padx=(8, 0))

        compression_row = ttk.Frame(frame)
        compression_row.pack(fill=tk.X, pady=(6, 0))
        ttk.Label(compression_row, text="Качество:").pack(side=tk.LEFT)
        self.compression_var = tk.StringVar(value=vc.DEFAULT_QUALITY_CHOICE[0])
        self.compression_combo = ttk.Combobox(
            compression_row,
            textvariable=self.compression_var,
            values=[title for title, _ in vc.QUALITY_CHOICES],
            state="readonly",
            width=44,
        )
        self.compression_combo.pack(side=tk.LEFT, padx=(8, 0))

        fps_row = ttk.Frame(frame)
        fps_row.pack(fill=tk.X, pady=(6, 0))
        ttk.Label(fps_row, text="Частота:").pack(side=tk.LEFT)
        self.fps_var = tk.StringVar(value=vc.DEFAULT_FPS_CHOICE[0])
        self.fps_combo = ttk.Combobox(
            fps_row,
            textvariable=self.fps_var,
            values=[title for title, _ in vc.FPS_CHOICES],
            state="readonly",
            width=36,
        )
        self.fps_combo.pack(side=tk.LEFT, padx=(8, 0))

        folder_row = ttk.Frame(frame)
        folder_row.pack(fill=tk.X, pady=(8, 0))
        ttk.Label(folder_row, text=f"Папка результата: {self._output_dir}", wraplength=470).pack(
            side=tk.LEFT
        )
        ttk.Button(folder_row, text="Открыть папку", command=self.open_folder).pack(
            side=tk.RIGHT
        )

        self.progress = ttk.Progressbar(frame, mode="determinate", maximum=100)
        self.progress.pack(fill=tk.X, pady=(16, 4))
        self.status_var = tk.StringVar(value="")
        ttk.Label(frame, textvariable=self.status_var, wraplength=600).pack(anchor=tk.W)

        buttons = ttk.Frame(frame)
        buttons.pack(fill=tk.X, side=tk.BOTTOM)
        self.convert_button = ttk.Button(
            buttons, text="Конвертировать", command=self.convert, state=tk.DISABLED
        )
        self.convert_button.pack(side=tk.LEFT)
        self.cancel_button = ttk.Button(
            buttons, text="Отмена", command=self.cancel, state=tk.DISABLED
        )
        self.cancel_button.pack(side=tk.LEFT, padx=(8, 0))
        ttk.Button(buttons, text="Закрыть", command=self._close).pack(side=tk.RIGHT)
        self.download_button = ttk.Button(
            buttons, text="Скачать ffmpeg…", command=lambda: download_ffmpeg(self.window)
        )

        if not self._ffmpeg:
            self.status_var.set("ffmpeg не найден. Нажмите «Скачать ffmpeg…».")
            self.choose_button.configure(state=tk.DISABLED)
            self.download_button.pack(side=tk.LEFT, padx=(8, 0))
        else:
            # Opening the converter goes straight to choosing the file.
            self.window.after(150, self.choose_file)

    # ------------------------------------------------------------ actions

    def set_ffmpeg(self, ffmpeg: str) -> None:
        """ffmpeg was downloaded while the window is open."""
        self._ffmpeg = ffmpeg  # a running conversion keeps the one it started with
        self.download_button.pack_forget()
        if self._conversion is None:
            self.choose_button.configure(state=tk.NORMAL)
            self.status_var.set(
                "ffmpeg установлен. " + ("Нажмите «Конвертировать»" if self._source else "Выберите видеофайл.")
            )

    def choose_file(self) -> None:
        if self._conversion is not None or not self._ffmpeg:
            return
        selected = filedialog.askopenfilename(
            parent=self.window,
            title="Выберите видеофайл",
            filetypes=vc.VIDEO_FILETYPES,
        )
        if not selected:
            return
        source = Path(selected)
        self.status_var.set("Чтение файла…")
        self.window.update_idletasks()
        try:
            info = vc.probe(self._ffmpeg, source)
        except Exception as error:
            self._source = None
            self.convert_button.configure(state=tk.DISABLED)
            self.status_var.set(f"Не удалось прочитать файл: {error}")
            return
        if info.width is None:
            self._source = None
            self.convert_button.configure(state=tk.DISABLED)
            self.path_var.set(str(source))
            self.info_var.set("В файле нет видеопотока")
            self.status_var.set("")
            return
        self._source = source
        self._info = info
        self.path_var.set(str(source))
        parts = [f"{info.width}x{info.height}"]
        if info.duration:
            minutes, seconds = divmod(int(info.duration), 60)
            hours, minutes = divmod(minutes, 60)
            parts.append(f"{hours}:{minutes:02d}:{seconds:02d}" if hours else f"{minutes}:{seconds:02d}")
        parts.append("со звуком" if info.has_audio else "без звука")
        self.info_var.set(", ".join(parts))
        self.progress.configure(value=0)
        self.status_var.set("Нажмите «Конвертировать»")
        self.convert_button.configure(state=tk.NORMAL)

    def convert(self) -> None:
        if self._source is None or self._info is None or not self._ffmpeg:
            return
        self.convert_button.configure(state=tk.DISABLED)
        self.choose_button.configure(state=tk.DISABLED)
        self.cancel_button.configure(state=tk.NORMAL)
        self.progress.configure(value=0, mode="determinate")
        self.status_var.set("Конвертация…")
        self._conversion = vc.Conversion(
            self._ffmpeg,
            self._source,
            self._output_dir,
            self._info,
            on_progress=lambda value: self._post(self._show_progress, value),
            on_done=lambda ok, message, path: self._post(self._finished, ok, message, path),
            preset=self._selected_preset(),
            fps_choice=self._selected_fps(),
            quality=self._selected_quality(),
        )
        self._conversion.start()

    def _selected_preset(self) -> vc.Preset:
        for preset in vc.PRESETS:
            if preset.title == self.preset_var.get():
                return preset
        return vc.DEFAULT_PRESET

    def _selected_quality(self) -> int:
        for title, value in vc.QUALITY_CHOICES:
            if title == self.compression_var.get():
                return value
        return vc.DEFAULT_QUALITY_CHOICE[1]

    def _selected_fps(self) -> float | None:
        for title, value in vc.FPS_CHOICES:
            if title == self.fps_var.get():
                return value
        return None

    def cancel(self) -> None:
        if self._conversion is not None:
            self.status_var.set("Отмена…")
            self._conversion.cancel()

    def open_folder(self) -> None:
        self._output_dir.mkdir(parents=True, exist_ok=True)
        os.startfile(str(self._output_dir))  # type: ignore[attr-defined]

    # ------------------------------------------------------------ helpers

    def _post(self, callback, *args) -> None:
        """Runs |callback| in the Tk thread (called from the worker thread)."""
        try:
            self.window.after(0, lambda: callback(*args))
        except (tk.TclError, RuntimeError):
            pass  # the window is already closed

    def _show_progress(self, fraction: float) -> None:
        if fraction < 0:
            self.progress.configure(mode="indeterminate")
            self.progress.start(40)
            return
        self.progress.configure(mode="determinate", value=fraction * 100)
        self.status_var.set(f"Конвертация… {int(fraction * 100)}%")

    def _finished(self, ok: bool, message: str, path: Path | None) -> None:
        self._conversion = None
        self.progress.stop()
        self.progress.configure(mode="determinate", value=100 if ok else 0)
        self.cancel_button.configure(state=tk.DISABLED)
        self.choose_button.configure(state=tk.NORMAL)
        self.convert_button.configure(state=tk.NORMAL if self._source else tk.DISABLED)
        if ok and path is not None:
            megabytes = path.stat().st_size / (1024 * 1024)
            self.status_var.set(
                f"Готово: {path.name} ({megabytes:.1f} МБ). "
                "Скопируйте файл в папку video на SD-карте устройства."
            )
        else:
            self.status_var.set(message)

    def _close(self) -> None:
        if self._conversion is not None:
            if not messagebox.askyesno(
                "Конвертер видео",
                "Конвертация идёт. Прервать и закрыть окно?",
                parent=self.window,
            ):
                return
            self._conversion.cancel()
        self.window.destroy()
