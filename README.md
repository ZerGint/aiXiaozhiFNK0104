# AI voice assistant firmware for Freenove ES3C40P and ES3C28P

Firmware for two Freenove ESP32-S3 touch-screen boards, built on the open-source
[xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) project (MIT):

| Board | Display | Board id in this repository |
|---|---|---|
| **ES3C40P** (FNK0104S) | 4.0" 480x320, ST7796 | `freenove-fnk0104s` |
| **ES3C28P** (FNK0104B) | 2.8" 320x240, ILI9341 | `freenove-fnk0104b` |

Ready-made images (full installation in the browser, updates over Wi-Fi) and the list of
changes are on the project page: **https://zergint.github.io/flasher/**. You only need this
repository if you want to read the code, change it or build the firmware yourself.

## What is in it

- Voice assistant (wake word, speech to the XiaoZhi server of your choice, MCP tools for the device).
- Russian, English, Ukrainian and Thai interface (chosen at build time; the board can switch by itself over the air).
- Colour themes, a touch interface with Home, Radio, Music, Weather and Settings pages.
- Internet radio, music from the SD card (MP3, FLAC and more), [Audius](https://audius.co/) and [Bandcamp](https://bandcamp.com/) streaming (free tracks of independent artists; streaming only, nothing is stored).
- Text files from the SD card read aloud with a bookmark, notes, reminders and timers.
- Weather ([Open-Meteo](https://open-meteo.com/) / [MET Norway](https://api.met.no/)), Home Assistant control.
- Neon-eyes and anime avatars, spectrum analyser, screensavers (including a flip clock).
- Built-in or external I2S output (MAX98357A amplifier, mono or stereo, or a PCM5102A DAC) and built-in or external I2S microphone (INMP441), chosen in Settings > Sound.
- Optional: songs generated on your PC through the [Music Bridge](tools/music_bridge/README.md) (a separate Windows program, GPL-3.0-or-later).
- Updates over Wi-Fi from the project page (`main/custom_ota_policy.cc`).

## Building

You need Windows, [PlatformIO](https://platformio.org/) (it installs ESP-IDF 6.1.0 and the
Xtensa GCC 15.2.0 toolchain that the published images are built with) and PowerShell.

```powershell
.\build_fnk.ps1                                          # ES3C40P, Russian
.\build_fnk.ps1 -Board freenove-fnk0104b -Language en    # ES3C28P, English
.\build_fnk.ps1 -Language uk                             # ES3C40P, Ukrainian
.\build_fnk.ps1 -Board freenove-fnk0104b -Language th    # ES3C28P, Thai
```

Thai (`th` / `th-TH`) adds Thai fonts with Thai text shaping (`main/display/thai_text.cc`),
a complete `th-TH` locale and the ICT-7 timezone. Thai is offered in Settings > System >
Language like the other languages and uses the same over-the-air switch as upstream.

The image is `build\xiaozhi.bin`. See [docs/BUILD_GUIDE.md](docs/BUILD_GUIDE.md) for what the
script does, the memory layout and how to flash. Components from the ESP-IDF component registry
are downloaded by the first build.

Source layout: `main/` the application (`boards/` the two boards, `display/` the interface,
`audio/`, `media/`, `music/`, `weather/`, `protocols/`), `partitions/` flash layouts, `scripts/` the
build and asset tools, `anime_face_assets/` the pictures of the anime avatar, `tools/music_bridge/` the PC program.
Text of the interface is in `main/assets/locales/<language>/language.json`; add a string there
(key `UI_...`) instead of writing text in the code.

## What is not here

- The images themselves (use the project page), `ffmpeg` and other programs (the Music Bridge downloads ffmpeg on request).
- Support for other boards of the upstream project: only the two boards above are kept. Take the upstream project for them.
- Any online music catalog other than Audius. The published images do not contain one either.

## Licences

Mixed, see [LICENSING.md](LICENSING.md):

- the upstream project and its changes: [MIT](LICENSE) (commercial use allowed);
- the files written for this project (listed in LICENSING.md): [PolyForm Noncommercial 1.0.0](LICENSE-NONCOMMERCIAL.md),
  **noncommercial use only**; ask for a separate licence for commercial use;
- the anime avatar pictures: CC BY-NC 4.0;
- the Music Bridge in `tools/music_bridge`: GPL-3.0-or-later;
- ESP-IDF, LVGL, ESP-SR, fonts and other components: their own licences, see [NOTICE.md](NOTICE.md).

The project is not affiliated with Freenove, Espressif or the XiaoZhi project; the names are used to say which hardware it is for.

---

## По-русски

Прошивка голосового ИИ-ассистента для плат Freenove **ES3C40P** (FNK0104S, экран 4.0") и **ES3C28P**
(FNK0104B, экран 2.8") на основе открытого проекта [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) (MIT).

Готовые образы (установка из браузера, обновление по Wi-Fi) и список изменений:
**https://zergint.github.io/flasher/**. Репозиторий нужен, если хочется читать код, менять его и собирать
прошивку самому: `.\build_fnk.ps1` (ES3C40P) или `.\build_fnk.ps1 -Board freenove-fnk0104b` (ES3C28P);
подробности в [docs/BUILD_GUIDE.md](docs/BUILD_GUIDE.md). Тексты интерфейса лежат в
`main/assets/locales/ru-RU/language.json`, `en-US/language.json` и `uk-UA/language.json`.

Здесь оставлены только две платы. Музыка — радио, карта памяти, Audius и Bandcamp (только потоковое
воспроизведение). Лицензии смешанные, см. [LICENSING.md](LICENSING.md): код исходного проекта — MIT; файлы,
написанные для этого проекта, — PolyForm Noncommercial (**только некоммерческое использование**, для коммерческого
нужна отдельная лицензия); картинки аниме-аватара — CC BY-NC 4.0; Music Bridge для ПК — GPL-3.0-or-later;
сторонние компоненты перечислены в [NOTICE.md](NOTICE.md).
