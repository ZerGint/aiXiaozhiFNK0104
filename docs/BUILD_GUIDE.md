# Build guide: ES3C40P (FNK0104S) and ES3C28P (FNK0104B)

## What you need

| Item | Version |
|---|---|
| Windows | 10 or 11, PowerShell 5.1 or 7 |
| [PlatformIO](https://platformio.org/) | any recent; it installs the packages below under `%USERPROFILE%\.platformio` |
| ESP-IDF | **6.1.0** (`packages\framework-espidf`) |
| Xtensa GCC | **15.2.0** (`packages\toolchain-xtensa-esp-elf`) |
| CMake, Ninja | the PlatformIO packages `tool-cmake`, `tool-ninja` |
| Python | 3.11 of the PlatformIO environment (`penv`), with PyYAML |

The published images are built with exactly this combination. The script refuses another
ESP-IDF or compiler version instead of building something untested. If PlatformIO keeps its
files elsewhere, pass `-PlatformIoHome`, `-IdfPath` or `-PythonExe`.

If the packages are missing, create any ESP32-S3 project in PlatformIO with the `espidf`
framework at version 6.1.0 once; it downloads them.

## Build

From the repository root:

```powershell
.\build_fnk.ps1                                          # ES3C40P, Russian interface
.\build_fnk.ps1 -Board freenove-fnk0104s -Language en    # ES3C40P, English
.\build_fnk.ps1 -Board freenove-fnk0104b                 # ES3C28P, Russian
.\build_fnk.ps1 -Board freenove-fnk0104b -Language en    # ES3C28P, English
.\build_fnk.ps1 -Language uk                             # ES3C40P, Ukrainian
```

If script execution is blocked: `powershell -NoProfile -ExecutionPolicy Bypass -File .\build_fnk.ps1`.

The script only sets variables of its own process, checks the tool versions and runs
`scripts/build.py <board> --name <es3c40p|es3c28p> --language <ru-RU|en-US|uk-UA>`, which reads the
build entry in `main/boards/<board>/config.json` (the extra `sdkconfig` options of the board),
selects the language and runs `idf.py build`. The result is `build\xiaozhi.bin`; the first
build downloads the components of the ESP-IDF component registry (several minutes).
`dependencies.lock` is restored after the build.

The script never flashes, erases or monitors the board.

## Flashing

The build already makes the **full image** of the whole flash: `build\merged-binary.bin` (bootloader, partition
table, boot data, application and the assets partition, in the 16 MB layout of `partitions/v2/16m_es3c.csv`). It is
the same kind of file as the images of the project page. Connect the board by USB (hold BOOT while plugging it in
if the port does not appear) and write it from address 0:

```powershell
python -m esptool --chip esp32s3 -p COM5 write-flash 0x0 build\merged-binary.bin
```

`python` is the one of PlatformIO (`%USERPROFILE%\.platformio\penv\Scripts\python.exe`), it has esptool; use your own
COM port. This **replaces everything**, including the saved settings (Wi-Fi and so on): the board starts as new.

To update only the application of a board that already runs this firmware, write `build\xiaozhi.bin` into the slot the
board runs from: `ota_0` at `0x20000` or `ota_1` at `0x610000` (see `partitions/v2/16m_es3c.csv`); the other slot is
used by the next update over the air. A wrong slot or address damages the settings or the other slot, so check the
table first.

The version of your build is in `firmware_version.json`. A board running a plain stable version (`x.y.z`) checks the project page for
updates (`main/custom_ota_policy.cc`), so a newer published version may be offered over your own build.

The browser installer at https://zergint.github.io/flasher/ does the same for the ready-made images.

## Changing the code

- **Interface texts**: `main/assets/locales/ru-RU/language.json`, `en-US/language.json` and `uk-UA/language.json`; keys are `UI_...`
  (`scripts/check_ui_strings.py` checks that both files have the same keys).
- **Board pins and options**: `main/boards/<board>/config.h`; board build options in `config.json`.
- **Features**: Kconfig options in `main/Kconfig.projbuild` (for example `FNK_AUDIUS_MUSIC`).
- **Fonts and icons**: `main/fonts/`, generators in `scripts/` (`make_nav_icons.py`, `make_saver_glyphs.py`).
- **Tests**: `python -m unittest discover -s scripts/tests`.

## The amplifier and the microphone

Chosen on the device, in Settings > Sound, not at build time. The external I2S amplifier
(MAX98357A) and microphone (INMP441) use the 4-pin IO connector; the wiring is described in
`main/boards/freenove-fnk0104s/ReadMe.md` and on the project page.
