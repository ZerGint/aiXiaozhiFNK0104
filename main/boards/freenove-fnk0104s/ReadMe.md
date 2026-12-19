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

`-Language` is `ru`, `en` or `uk`. See `docs/BUILD_GUIDE.md`.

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

## Notes, timer and text files

The same on both boards; all three are used by voice (MCP tools `notes`,
`timer`, `texts.*`). The "..." button of the navigation opens the pages Notes
and Text.

- **Notes** (`main/notes/`): up to 30, in the NVS namespace `notes`. A time
  without a day repeats daily, a time with a day rings once, without a time the
  note is only listed. The signal is three beeps, repeated every minute up to
  five times; media is paused for it. The clock is checked against the server
  once a day.
- **Timer**: one at a time, up to 24 hours, kept in RAM (a restart clears it).
  It is shown in place of the weather, also on the screensavers.
- **Text files** (`main/media/text_files.cc`): the folder `/texts` of the SD card
  (`.txt`, `.md`, `.csv`, `.json`, `.log`; UTF-8, UTF-16 with a byte order mark
  or Windows-1251; the first 256 KiB of a file). The board only reads them. The
  places where reading aloud stopped are in `/text_bookmarks.json` on the card.
  **What the assistant searches or reads is sent to its server**: do not keep
  private data in this folder.

## Screen frequency

Settings > Screen > Screen frequency chooses the SPI clock of the panel: 80 MHz
(default) or 40 MHz; on FNK0104B 40 MHz (default) or 20 MHz. The choice is
stored in NVS (`display/slow_bus`) and applied after a restart. The lower clock
is for boards that show stray dashes or lines.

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

The external interface uses I2S1 at 48 kHz, 16-bit stereo (32-bit slots with
the external microphone or in stereo mode). Native 48 kHz media bypasses
conversion; 44.1, 24, and 16 kHz sources are converted to 48 kHz by a
persistent `esp_ae_rate_cvt` converter without resetting fractional/filter
state at decoded-block boundaries. In mono mode media PCM is mixed down to
mono before conversion and each sample is duplicated into the left and right
slots; MCLK is unused.

### Mono or stereo

Settings > Sound > External output chooses Mono (default) or Stereo (NVS
`audio/external_dac`, applied after a restart). The choice is active only with
Amplifier = External. FNK0104B has the same pins and the same settings.

| What is connected | Choose |
| --- | --- |
| One MAX98357A with one speaker | Mono |
| MAX98357A I2S stereo module with two speakers | Stereo |
| PCM5102A stereo DAC | Stereo |

In stereo, music and radio keep their left and right channels (converted to
48 kHz in stereo) and the volume is applied in 32 bits; the AI voice and
system sounds stay mono on both channels. The signal does not depend on the
module. The external microphone still works: it shares BCLK and WS, its data
stays on GPIO3.

### MAX98357A I2S stereo module

![MAX98357A stereo module wiring](max98357a_stereo_wiring.svg)

| Module pin | Connect to |
| --- | --- |
| VIN | 5V |
| GND | GND |
| BCLK | GPIO2 |
| LRC (WS) | GPIO21 |
| DIN | GPIO14 |

Leave SD and GAIN, if the module has them, as the module sets them. Each
speaker goes to its own pair of outputs: the outputs are bridged, so never join
the minus wires of the speakers together or to GND. If left and right are
swapped, swap the speakers.

### PCM5102A stereo DAC

![PCM5102A wiring](pcm5102a_wiring.svg)

Power: the UART connector's +5 pin is 5 V on USB and the battery voltage
(3.0-4.2 V) on battery; the module's own 3.3 V regulator accepts both. The
I2C connector's 3V3 also works.

| PCM5102A module pin | Connect to |
| --- | --- |
| VIN | 5V (or 3.3V, per the module) |
| GND | GND |
| BCK | GPIO2 |
| LCK | GPIO21 |
| DIN | GPIO14 |
| SCK | GND (internal clock from BCK) |
| FMT | GND (I2S) |
| XSMT | 3.3V (unmuted) |

FLT and DEMP to GND. The PCM5102A has a line-level output: connect it to an
amplifier or powered speakers, not directly to a speaker.
