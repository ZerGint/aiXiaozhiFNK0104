# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
import re
import unittest


def is_version(line):
    return bool(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", line))


def number(version):
    return tuple(int(part) for part in version.split("."))


def select(file, current, offered, max_bytes):
    """The same steps as update_history::Select in main/ota/update_history.h."""
    result, section = "", ""
    wanted = offered_seen = full = False

    def finish():
        nonlocal result, section, full
        section = section.rstrip("\n")
        if section and not full:
            if result and len(result.encode()) + 2 + len(section.encode()) > max_bytes:
                full = True
            else:
                result += ("\n\n" if result else "") + section
        section = ""

    for line in file.split("\n"):
        line = line.removesuffix("\r")
        if is_version(line):
            finish()
            wanted = number(current) < number(line) <= number(offered)
            offered_seen = offered_seen or line == offered
        if wanted:
            section += line + "\n"
    finish()
    return result if offered_seen else ""


FILE = "1.3.12\n- c\n- d\n\n1.3.11\n- b 1.3.9 x\n\n1.3.10\n- a\n\n1.3.9\n- z\n"
NEWEST = "1.3.12\n- c\n- d"


class UpdateHistoryTests(unittest.TestCase):
    def test_every_version_after_the_installed_one(self):
        self.assertEqual(select(FILE, "1.3.11", "1.3.12", 999), NEWEST)
        self.assertEqual(select(FILE, "1.3.10", "1.3.12", 999), NEWEST + "\n\n1.3.11\n- b 1.3.9 x")
        self.assertEqual(select(FILE, "1.3.9", "1.3.11", 999), "1.3.11\n- b 1.3.9 x\n\n1.3.10\n- a")
        self.assertTrue(select(FILE, "1.2.4", "1.3.12", 999).endswith("1.3.9\n- z"))

    def test_whole_sections_and_no_holes(self):
        self.assertEqual(select(FILE, "1.3.8", "1.3.12", 20), NEWEST)
        self.assertEqual(select(FILE, "1.3.8", "1.3.12", 3), NEWEST)

    def test_old_copy_or_another_page_gives_nothing(self):
        for text in ("", "<html>404</html>", FILE):
            self.assertEqual(select(text, "1.3.10", "1.3.13", 999), "")

    def test_line_ends(self):
        self.assertEqual(select(FILE.replace("\n", "\r\n"), "1.3.11", "1.3.12", 999), NEWEST)
        self.assertEqual(select("1.3.12\n- q", "1.3.8", "1.3.12", 99), "1.3.12\n- q")


if __name__ == "__main__":
    unittest.main()
