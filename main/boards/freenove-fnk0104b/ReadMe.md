# Freenove FNK0104B (ESP32-S3 2.8-inch ILI9341 display)

This is a separate board identity for the FNK0104B hardware variant.  It is
kept separate from `freenove-fnk0104s` so the two boards cannot share an OTA
compatibility identity accidentally.

Current hardware configuration:

- ILI9341 SPI display, 320x240 landscape;
- FT6336 touch controller on I2C address `0x38`;
- onboard ES8311 audio path, or an external I2S amplifier / DAC;
- 1-bit SDMMC storage;
- ESP32-S3 target.

## User interface

FNK0104B runs the same interface as FNK0104S: anime face, weather panel,
radio/SD player, quick settings, Home Assistant web portal and status, boot
animation and the minimal updater screen.

The shared layout code is written for the S 480x320 canvas. For B,
`lcd_display.cc` converts every coordinate when an object is configured
(width x2/3, height x3/4; square sizes and radii use the width factor), so LVGL
renders natively on the 320x240 panel and touch hit-testing needs no
transform. Fonts are replaced at compile time with smaller faces:

| FNK0104S | FNK0104B |
|---|---|
| `font_noto_sans_basic_20_4` (theme text) | `font_noto_sans_basic_16_4` |
| `font_material_symbols_20_4` (icons) | `font_material_symbols_16_4` |
| `font_noto_sans_radio_16_4` | `font_noto_sans_radio_12_4` |
| Montserrat 14 (`LV_FONT_DEFAULT`) | Montserrat 12 (IP address: 10) |
| `font_noto_sans_basic_30_4` | `font_noto_sans_basic_20_4` |

The 240 px anime face artwork is scaled to 160 px with one LVGL transform on
the face root only.

Notes, the timer and the text files of the SD card work as on FNK0104S, see
[there](../freenove-fnk0104s/ReadMe.md#notes-timer-and-text-files).

## Partitions and updates

Both boards use `partitions/v2/16m_es3c.csv`: NVS 80 KiB at `0x9000`, otadata
at `0x1D000`, two 5.94 MiB app slots (`ota_0` at `0x20000`, `ota_1` at
`0x610000`) and a 4 MiB assets partition at `0xC00000`.

Updates come from the `ZerGint/flasher` repository, one schema-2 manifest per
board: `update/ES3C40P/stable.json` (board `es3c40p`, FNK0104S) and
`update/ES3C28P/stable.json` (board `es3c28p`, FNK0104B). Its `variants` are
keyed by the interface language (`RU`, `EN`); the device takes the entry of
its own language and requires `language`, `board` and `chip` to match. A
normal update needs a strictly newer version. Settings > System > Language
installs the build of another language when it has the same or a newer
version. The manifest check, the download and the installer apply the same
rule.

Published name: ES3C28P. The amplifier and the external output (mono or
stereo: one MAX98357A, a MAX98357A I2S stereo module or a PCM5102A) are chosen
in Settings > Sound. The pins are the same as on S, see
[its wiring](../freenove-fnk0104s/ReadMe.md#external-i2s-speaker). Boards running firmware older than 1.3.0 use the old partition table and
must be flashed once with the full image.

Build with:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build_fnk.ps1 -Board freenove-fnk0104b -Variant release -Language ru
```
