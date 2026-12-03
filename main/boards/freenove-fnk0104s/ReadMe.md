# Freenove FNK0104S (ESP32-S3 4.0" IPS Display)

## Hardware Overview
- **MCU**: ESP32-S3 (8MB OPI PSRAM)
- **Display**: 4.0" IPS 320x480 (ST7796 SPI Controller)
- **Touchscreen**: FT6336 I2C Controller
- **Audio Codec**: ES8311 (I2S + I2C)
- **Storage**: MicroSD Card Slot
- **Connectivity**: Wi-Fi & Bluetooth LE

Published name: ES3C40P.

## Build Command
```powershell
.\build_fnk.ps1 -Board freenove-fnk0104s -Language ru
```

`-Language` is `ru` or `en`. See `docs/BUILD_GUIDE.md`.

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

## External I2S speaker

Settings > Sound > Amplifier chooses the built-in ES8311/FM8002E output
(default) or a MAX98357A-compatible amplifier; the ES8311 keeps recording
the microphone in both cases. The choice is stored in NVS
(`audio/external_amp`) and applied after the restart the device asks for.

For temporary external-output diagnosis, enable
`CONFIG_FNK_EXTERNAL_I2S_DIAGNOSTICS` to log one-second PCM level summaries.
Disable diagnostics for normal firmware.

| Amplifier signal | FNK0104S pin |
| --- | --- |
| BCLK | GPIO2 |
| WS / LRCLK | GPIO21 |
| DIN | GPIO14 |

The external interface uses I2S1 at 48 kHz, 16-bit stereo. Media PCM is mixed
down to mono before a persistent `esp_ae_rate_cvt` converter. Native 48 kHz
media bypasses conversion; 44.1, 24, and 16 kHz sources are converted to 48 kHz
without resetting fractional/filter state at decoded-block boundaries. The firmware
duplicates each mono PCM sample into the left and right slots; MCLK is unused.
