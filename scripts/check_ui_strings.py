#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
"""Checks the UI language tables of the ES3C40P / ES3C28P firmware.

1. Every UI_* key of main/assets/locales/ru-RU/language.json exists in en-US and the other way round.
2. The UI sources contain no Cyrillic string literals: the text of the interface lives in the language tables
  . A few files hold Russian words as data, not as interface text; they are listed below.

Run from the project root:  python scripts/check_ui_strings.py
Exit code 0 = fine, 1 = something to fix.
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAIN = os.path.join(ROOT, 'main')
CYRILLIC = re.compile('[А-Яа-яЁё]')

# Russian words that are data: spoken platform names and matching words for the game search, and examples inside
# the instructions that are sent to the assistant. They are not interface text.
ALLOWED = {
    'media/radio_browser.cc',
    'media/online_music.cc',
    'home_assistant.cc',  # matching words and assistant tool descriptions
}
# A literal on a line with this marker is data, not interface text.
DATA_MARK = 'ui-strings: data'


def literals_with_cyrillic(path):
    src = open(path, encoding='utf-8', errors='replace').read()
    found, i, n, line = [], 0, len(src), 1
    while i < n:
        c = src[i]
        if c == '\n':
            line += 1
            i += 1
        elif src.startswith('//', i):
            j = src.find('\n', i)
            i = n if j < 0 else j
        elif src.startswith('/*', i):
            j = src.find('*/', i + 2)
            j = n if j < 0 else j + 2
            line += src.count('\n', i, j)
            i = j
        elif c == "'":
            j = i + 1
            while j < n and src[j] != "'":
                j += 2 if src[j] == '\\' else 1
            i = j + 1
        elif c == '"':
            j = i + 1
            while j < n and src[j] != '"':
                j += 2 if src[j] == '\\' else 1
            body = src[i + 1:j]
            line_start = src.rfind('\n', 0, i) + 1
            line_end = src.find('\n', j)
            marked = DATA_MARK in src[line_start:line_end if line_end >= 0 else n]
            if CYRILLIC.search(body) and not marked:
                found.append((line, body[:60]))
            line += body.count('\n')
            i = j + 1
        else:
            i += 1
    return found


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    problems = 0
    tables = {}
    for lang in ('ru-RU', 'en-US'):
        path = os.path.join(MAIN, 'assets', 'locales', lang, 'language.json')
        tables[lang] = {k for k in json.load(open(path, encoding='utf-8'))['strings'] if k.startswith('UI_')}
    for key in sorted(tables['ru-RU'] - tables['en-US']):
        print('missing in en-US:', key)
        problems += 1
    for key in sorted(tables['en-US'] - tables['ru-RU']):
        print('missing in ru-RU:', key)
        problems += 1

    for base, _, names in os.walk(MAIN):
        if os.sep + 'build' in base or 'managed_components' in base or os.sep + 'assets' in base:
            continue
        for name in names:
            if not name.endswith(('.cc', '.c', '.h')):
                continue
            path = os.path.join(base, name)
            relative = os.path.relpath(path, MAIN).replace(os.sep, '/')
            if relative in ALLOWED:
                continue
            for line, text in literals_with_cyrillic(path):
                print('Cyrillic literal in %s:%d: %s' % (relative, line, text))
                problems += 1
    print('OK' if problems == 0 else '%d problem(s)' % problems)
    return 0 if problems == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
