# Contributing

Bug reports, questions and pull requests are welcome.

## Reporting a problem

Open an issue and tell us: the board (ES3C40P 4.0" or ES3C28P 2.8"), the firmware version (Settings > System), the
interface language, what you did and what happened. A serial log helps; **remove your Wi-Fi name and password,
tokens and addresses from it first**.

## Pull requests

- One change per pull request, with a short description of why.
- Say which board(s) you tested on. If you could not test on hardware, say so.
- Build at least one board (`.\build_fnk.ps1`, see [docs/BUILD_GUIDE.md](docs/BUILD_GUIDE.md)) and run
  `python -m unittest discover -s scripts/tests` and `python scripts/check_ui_strings.py`.
- Texts of the interface go to `main/assets/locales/ru-RU/language.json` and `en-US/language.json` (the same key in both), not into the code.
- Do not add logs, ROMs, BIOS files, firmware images, keys or other people's code with an incompatible licence.

## Licence of your contribution

The licences of this repository are explained in [LICENSING.md](LICENSING.md). By sending a pull request you confirm
that the work is yours (or that you may send it) and agree that:

- a change to a file under the **MIT** licence is licensed under MIT;
- a change to a file under **PolyForm Noncommercial 1.0.0** (the files listed in LICENSING.md, marked with
  `SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0`) is licensed under that licence for everyone, and in addition you
  give the maintainer (ZerGint) a perpetual, worldwide, irrevocable, royalty-free right to use, change, distribute and
  sublicense your contribution on any terms, including commercial ones.

If you do not agree, please do not send code for those files; an issue with the idea is still very welcome.
