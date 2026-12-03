"""Fetches ffmpeg.exe when the user asks for it.

The bridge does not ship ffmpeg: it is a separate program under the GNU GPL,
downloaded by the user from the site of its builder into the ``ffmpeg`` folder
next to the bridge, the only place where ``BridgeConfig.find_ffmpeg`` looks.
"""

from __future__ import annotations

import hashlib
import subprocess
import threading
import urllib.request
import zipfile
from pathlib import Path
from typing import Callable

# One of the Windows builds that ffmpeg.org links to.
SOURCE_PAGE = "https://www.gyan.dev/ffmpeg/builds/"
ARCHIVE_URL = SOURCE_PAGE + "ffmpeg-release-essentials.zip"
APPROXIMATE_MEGABYTES = 115

_USER_AGENT = "FNKMusicBridge"
_CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


class Cancelled(Exception):
    """The user stopped the download."""


def _open(url: str):
    request = urllib.request.Request(url, headers={"User-Agent": _USER_AGENT})
    return urllib.request.urlopen(request, timeout=60)


def _extract(bundle: zipfile.ZipFile, member: str, target: Path) -> None:
    # The target name is ours, so a path inside the archive cannot place a file.
    with bundle.open(member) as source, target.open("wb") as output:
        while block := source.read(1024 * 1024):
            output.write(block)


def install_ffmpeg(
    directory: Path,
    on_progress: Callable[[int, int], None],
    cancel: threading.Event,
) -> Path:
    """Downloads the build, checks it and puts ffmpeg.exe into |directory|.

    |on_progress(received, total)| is called from the calling thread; |total|
    is 0 when the server does not tell it.  Raises Cancelled, OSError or
    RuntimeError; on a failure no new files are left behind.
    """
    directory.mkdir(parents=True, exist_ok=True)
    archive = directory / "ffmpeg-download.zip.part"
    partial = directory / "ffmpeg.exe.part"
    target = directory / "ffmpeg.exe"
    try:
        digest = hashlib.sha256()
        with _open(ARCHIVE_URL) as response:
            address = response.geturl()  # the versioned file behind the "release" address
            total = int(response.headers.get("Content-Length") or 0)
            received = 0
            with archive.open("wb") as output:
                while block := response.read(256 * 1024):
                    if cancel.is_set():
                        raise Cancelled()
                    output.write(block)
                    digest.update(block)
                    received += len(block)
                    on_progress(received, total)
        with _open(address + ".sha256") as response:
            published = response.read(200).decode("ascii", "replace").split()
        if not published or digest.hexdigest() != published[0].lower():
            raise RuntimeError("контрольная сумма скачанного архива не совпала")
        with zipfile.ZipFile(archive) as bundle:
            names = bundle.namelist()
            programs = [name for name in names if name.endswith("/bin/ffmpeg.exe")]
            if len(programs) != 1:
                raise RuntimeError("в архиве нет ffmpeg.exe")
            root = programs[0][: -len("bin/ffmpeg.exe")]
            _extract(bundle, programs[0], partial)
            for name in ("LICENSE", "README.txt"):  # the licence stays beside the program
                if root + name in names:
                    _extract(bundle, root + name, directory / name)
        if cancel.is_set():
            raise Cancelled()
        check = subprocess.run(
            [str(partial), "-hide_banner", "-version"],
            capture_output=True,
            creationflags=_CREATE_NO_WINDOW,
            timeout=60,
        )
        if check.returncode != 0:
            raise RuntimeError("скачанный ffmpeg.exe не запускается")
        partial.replace(target)
        return target
    finally:
        archive.unlink(missing_ok=True)
        partial.unlink(missing_ok=True)
