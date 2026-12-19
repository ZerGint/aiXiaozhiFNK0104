# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
import re
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "main"
# Everything the FNK0104 boards register for the assistant.
BASE = ("mcp_server.cc", "home_assistant.cc", "media/radio_browser.cc", "media/audius_tool.cc",
        "weather/weather_service.cc", "notes/notes_service.cc", "media/text_files.cc")
GENERATED_MUSIC = ("music/music_service.cc",)  # Settings > Screen > GEN
NO_CAMERA = {"self.camera.take_photo"}
SERVER_LIMIT = 32  # "The number of tools has reached the limit 32"


def tools(files):
    names = []
    for name in files:
        source = (MAIN / name).read_text(encoding="utf-8")
        names += re.findall(r'\bAdd(?:Background|Async)?Tool\(\s*"([\w.]+)"', source)
    return [name for name in names if name not in NO_CAMERA]


class McpToolLimitTests(unittest.TestCase):
    def test_tools_fit_the_server_with_generated_music_on(self):
        names = tools(BASE + GENERATED_MUSIC)
        self.assertEqual(len(names), len(set(names)))
        for name in ("self.weather", "music.play", "music.generate", "notes", "timer", "texts.read"):
            self.assertIn(name, names)  # the pattern still finds them
        self.assertLessEqual(len(names), SERVER_LIMIT, names)


if __name__ == "__main__":
    unittest.main()
