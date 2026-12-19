# Third-party components

The licences of the files of this repository are described in [LICENSING.md](LICENSING.md). The firmware is built together with
the components below, each under its own licence. The complete list with the licence texts of one release is
published with the images (project page: https://zergint.github.io/flasher/licenses/). A build downloads the
components of the ESP-IDF component registry; their licences are in the downloaded folders (`managed_components/`).

| Component | Licence |
|---|---|
| [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32), Copyright (c) Shenzhen Xinzhi Future Technology Co., Ltd. (the base of this firmware) | MIT |
| [ESP-IDF](https://github.com/espressif/esp-idf) and most Espressif components | Apache-2.0 |
| [esp-sr](https://github.com/espressif/esp-sr) with the wake word models, Espressif audio codecs | Espressif licences, for Espressif chips only |
| [LVGL](https://lvgl.io), cJSON, FreeRTOS | MIT |
| lwIP | BSD-3-Clause |
| [Noto Sans, Noto Emoji](https://fonts.google.com/noto), Copyright The Noto Project Authors | SIL OFL 1.1 |
| [Material Symbols](https://fonts.google.com/icons), Copyright Google | Apache-2.0 |
| [LodePNG](https://github.com/lvandeve/lodepng), Copyright Lode Vandevenne | zlib |
| [Montserrat](https://github.com/JulietaUla/Montserrat) | SIL OFL 1.1 |
| [Barlow](https://github.com/jpt/barlow), Copyright 2017 The Barlow Project Authors | SIL OFL 1.1 |
| [Font Awesome Free](https://fontawesome.com) symbols | SIL OFL 1.1, CC BY 4.0 |
| Noto Color Emoji pictures, Copyright Google | Apache-2.0 |
| Root certificates from [Mozilla](https://curl.se/docs/caextract.html) | MPL-2.0 |
| Weather data: [Open-Meteo.com](https://open-meteo.com/), [MET Norway](https://api.met.no/) | CC BY 4.0 |
| Music streamed from [Audius](https://audius.co/); the tracks belong to their authors | [Audius API terms](https://audius.co/legal/api-terms) |
| Interface click sound, [Kenney](https://kenney.nl) | CC0 |

`tools/music_bridge` (the Windows program that generates songs through a local WanGP) is a separate work under
GPL-3.0-or-later; see `tools/music_bridge/LICENSE`. It uses mutagen (GPL-2.0-or-later), FastAPI (MIT) and other
Python packages; ffmpeg is not included, the program downloads it on request.

Trademarks (Freenove, Espressif, XiaoZhi, Audius and others) belong to their owners and are named only to say which
hardware and services the firmware works with.
