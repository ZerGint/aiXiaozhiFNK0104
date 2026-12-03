"""Window that downloads ffmpeg after the user agrees."""

from __future__ import annotations

import threading
import tkinter as tk
import webbrowser
from pathlib import Path
from tkinter import ttk
from typing import Callable

from tools.music_bridge import ffmpeg_download as fd


class FfmpegDownloadWindow:
    def __init__(
        self, parent: tk.Misc, bridge_dir: Path, on_installed: Callable[[Path], None]
    ) -> None:
        self._directory = bridge_dir / "ffmpeg"
        self._on_installed = on_installed
        self._cancel = threading.Event()
        self._busy = False
        self._percent = -1

        self.window = tk.Toplevel(parent)
        self.window.title("Скачать ffmpeg")
        self.window.geometry("560x290")
        self.window.minsize(520, 270)
        self.window.transient(parent)
        self.window.protocol("WM_DELETE_WINDOW", self._close)

        frame = ttk.Frame(self.window, padding=14)
        frame.pack(fill=tk.BOTH, expand=True)
        ttk.Label(
            frame,
            text=(
                "ffmpeg нужен для конвертации видео и звука. Он не входит в FNK Music "
                "Bridge: это отдельная свободная программа под лицензией GNU GPL.\n\n"
                f"По кнопке «Скачать» сборка release essentials (около "
                f"{fd.APPROXIMATE_MEGABYTES} МБ) загружается с сайта gyan.dev и "
                f"ffmpeg.exe кладётся в папку:\n{self._directory}"
            ),
            wraplength=520,
            justify=tk.LEFT,
        ).pack(anchor=tk.W)
        ttk.Button(
            frame, text="Открыть сайт сборки", command=lambda: webbrowser.open(fd.SOURCE_PAGE)
        ).pack(anchor=tk.W, pady=(8, 0))

        self.progress = ttk.Progressbar(frame, mode="determinate", maximum=100)
        self.progress.pack(fill=tk.X, pady=(14, 4))
        self.status_var = tk.StringVar(value="")
        ttk.Label(frame, textvariable=self.status_var, wraplength=520).pack(anchor=tk.W)

        buttons = ttk.Frame(frame)
        buttons.pack(fill=tk.X, side=tk.BOTTOM)
        self.download_button = ttk.Button(buttons, text="Скачать", command=self.start)
        self.download_button.pack(side=tk.LEFT)
        self.close_button = ttk.Button(buttons, text="Закрыть", command=self._close)
        self.close_button.pack(side=tk.RIGHT)

    def start(self) -> None:
        if self._busy:
            return
        self._busy = True
        self._percent = -1
        self._cancel.clear()
        self.download_button.configure(state=tk.DISABLED)
        self.close_button.configure(text="Отмена")
        self.status_var.set("Подключение…")
        threading.Thread(target=self._run, name="ffmpeg-download", daemon=True).start()

    # ------------------------------------------------------------ worker

    def _run(self) -> None:
        try:
            path = fd.install_ffmpeg(self._directory, self._report, self._cancel)
        except fd.Cancelled:
            self._post(self._failed, "Загрузка отменена")
        except Exception as error:  # reported to the user
            self._post(self._failed, f"Не получилось: {error}")
        else:
            self._post(self._finished, path)

    def _report(self, received: int, total: int) -> None:
        percent = received * 100 // total if total else 0
        if percent != self._percent:
            self._percent = percent
            self._post(self._show_progress, percent, received)

    def _post(self, callback, *args) -> None:
        """Runs |callback| in the Tk thread."""
        try:
            self.window.after(0, lambda: callback(*args))
        except (tk.TclError, RuntimeError):
            pass  # the window is already closed

    # ------------------------------------------------------------ Tk thread

    def _show_progress(self, percent: int, received: int) -> None:
        self.progress.configure(value=percent)
        done = f"Загружено {received // (1024 * 1024)} МБ"
        self.status_var.set(done + (f" ({percent}%)" if percent else ""))
        if percent >= 100:
            self.status_var.set("Проверка и распаковка…")

    def _failed(self, message: str) -> None:
        self._busy = False
        self.progress.configure(value=0)
        self.status_var.set(message)
        self.download_button.configure(state=tk.NORMAL)
        self.close_button.configure(text="Закрыть")

    def _finished(self, path: Path) -> None:
        self._busy = False
        self.progress.configure(value=100)
        self.status_var.set("ffmpeg установлен.")
        self.close_button.configure(text="Закрыть")
        self._on_installed(path)

    def _close(self) -> None:
        if self._busy:
            self._cancel.set()  # the window stays until the worker answers
            self.status_var.set("Отмена…")
            return
        self.window.destroy()
