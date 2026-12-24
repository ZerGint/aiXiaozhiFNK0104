# Licensing of this repository

This repository combines work under different licences. Which licence applies to a file is decided by the rules below.

## 1. MIT: the upstream project and its changes

Everything that is not named in section 2, 3 or 4 is under the **MIT licence** ([LICENSE](LICENSE)). It is the code of the
[xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) project (the assistant core, the common board code, the display
and audio frameworks, protocols, MCP and so on) together with the changes made to its files here. MIT allows commercial
use; the copyright notice must stay.

## 2. PolyForm Noncommercial 1.0.0: files written for this project

The files listed at the end of this document were written by ZerGint for the ES3C40P / ES3C28P firmware (the boards,
the radio and the music player, the neon and anime faces, Audius, weather, Home Assistant, the music generation client,
themes, update logic and similar). They are licensed
under the **[PolyForm Noncommercial License 1.0.0](LICENSE-NONCOMMERCIAL.md)**:

- You may use, change and share them for **any noncommercial purpose**: at home, for hobby projects, study, research,
  and by charities, schools, public bodies and the like (the licence text lists them).
- You may **not** use them for a commercial purpose, for example in a product or service that is sold or that earns
  money, without a separate written licence. To ask for one, open an issue in this repository.
- Keep the `Required Notice:` line of [LICENSE-NONCOMMERCIAL.md](LICENSE-NONCOMMERCIAL.md) and the licence text when you pass the files on.

Source files carry the line `SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0`. Files that cannot carry a comment
(pictures, sounds, JSON) are covered by the list below.

This licence is not an open-source licence in the sense of the Open Source Definition, because it forbids commercial use.
The firmware as a whole can be used and built for noncommercial purposes; a commercial user has to replace the files of
section 2 or obtain a licence for them.

## 3. Anime avatar pictures: CC BY-NC 4.0

The pictures in `anime_face_assets/` were drawn by ZerGint with the help of an AI tool and edited by hand layer by layer.
They are licensed under [Creative Commons Attribution-NonCommercial 4.0](https://creativecommons.org/licenses/by-nc/4.0/).

## 4. Other components

- `tools/music_bridge` (the Windows program): **GPL-3.0-or-later**, see `tools/music_bridge/LICENSE`. That programme was
  published under this licence earlier, and that stays.
- Fonts, icons, sounds and libraries: under their own licences, see [NOTICE.md](NOTICE.md). The fonts in `main/fonts/` are
  made from fonts under the SIL Open Font License and stay under it.

Contributions to the files of section 2 are accepted under the same licence.

## Files under section 2

- `build_fnk.cmd`
- `build_fnk.ps1`
- `firmware_version.json`
- `main/assets/common/reminder.ogg`
- `main/assets/common/timer.ogg`
- `main/audio/wake_words/wake_model_choice.h`
- `main/boards/freenove-fnk0104b/ReadMe.md`
- `main/boards/freenove-fnk0104b/config.h`
- `main/boards/freenove-fnk0104b/config.json`
- `main/boards/freenove-fnk0104b/fnk0104b_lcd_display.cc`
- `main/boards/freenove-fnk0104b/fnk0104b_lcd_display.h`
- `main/boards/freenove-fnk0104b/freenove_fnk0104b_board.cc`
- `main/boards/freenove-fnk0104s/ReadMe.md`
- `main/boards/freenove-fnk0104s/config.h`
- `main/boards/freenove-fnk0104s/config.json`
- `main/boards/freenove-fnk0104s/external_i2s_audio_codec.cc`
- `main/boards/freenove-fnk0104s/external_i2s_audio_codec.h`
- `main/boards/freenove-fnk0104s/freenove_fnk0104s_board.cc`
- `main/boards/freenove-fnk0104s/home_assistant_settings_server.cc`
- `main/boards/freenove-fnk0104s/home_assistant_settings_server.h`
- `main/boards/freenove-fnk0104s/max98357a_stereo_wiring.svg`
- `main/boards/freenove-fnk0104s/music_portal.html`
- `main/boards/freenove-fnk0104s/pcm5102a_wiring.svg`
- `main/boards/freenove-fnk0104s/web_files.cc`
- `main/boards/freenove-fnk0104s/web_files.h`
- `main/custom_ota_policy.cc`
- `main/custom_ota_policy.h`
- `main/display/anime_face.cc`
- `main/display/anime_face.h`
- `main/display/face_reaction.h`
- `main/display/flip_clock.cc`
- `main/display/flip_clock.h`
- `main/display/flip_glyphs.c`
- `main/display/flip_glyphs.h`
- `main/display/fnk_face.h`
- `main/display/lvgl_psram_allocator.c`
- `main/display/nav_icons.c`
- `main/display/nav_icons.h`
- `main/display/neon_core.cc`
- `main/display/neon_core.h`
- `main/display/neon_face.cc`
- `main/display/neon_face.h`
- `main/display/saver_glyphs.c`
- `main/display/saver_glyphs.h`
- `main/display/ui_theme.h`
- `main/home_assistant.cc`
- `main/home_assistant.h`
- `main/managers/app_manager.cc`
- `main/managers/app_manager.h`
- `main/managers/audio_manager.cc`
- `main/managers/audio_manager.h`
- `main/managers/event_system.h`
- `main/managers/gamepad_manager.cc`
- `main/managers/gamepad_manager.h`
- `main/managers/resource_manager.cc`
- `main/managers/resource_manager.h`
- `main/managers/storage_manager.cc`
- `main/managers/storage_manager.h`
- `main/media/audius_music.cc`
- `main/media/audius_music.h`
- `main/media/audius_parse.cc`
- `main/media/audius_parse.h`
- `main/media/audius_tool.cc`
- `main/media/bandcamp_music.cc`
- `main/media/bandcamp_music.h`
- `main/media/cover_art.cc`
- `main/media/cover_art.h`
- `main/media/flac_file.cc`
- `main/media/flac_file.h`
- `main/media/hls_source.cc`
- `main/media/hls_source.h`
- `main/media/internet_radio_player.cc`
- `main/media/internet_radio_player.h`
- `main/media/manual_radio.cc`
- `main/media/manual_radio.h`
- `main/media/media_audio_output.cc`
- `main/media/media_audio_output.h`
- `main/media/media_player.cc`
- `main/media/media_player.h`
- `main/media/media_resume.cc`
- `main/media/media_resume.h`
- `main/media/musicbrainz_metadata.cc`
- `main/media/musicbrainz_metadata.h`
- `main/media/radio_binary_codec.cc`
- `main/media/radio_binary_codec.h`
- `main/media/radio_binary_io.cc`
- `main/media/radio_binary_io.h`
- `main/media/radio_browser.cc`
- `main/media/radio_browser.h`
- `main/media/radio_json_framer.h`
- `main/media/radio_memory_diag.h`
- `main/media/radio_storage.cc`
- `main/media/radio_storage.h`
- `main/media/sd_music_player.cc`
- `main/media/sd_music_player.h`
- `main/media/spectrum_analyzer.cc`
- `main/media/spectrum_analyzer.h`
- `main/media/text_core.cc`
- `main/media/text_core.h`
- `main/media/text_files.cc`
- `main/media/text_files.h`
- `main/media/track_title.cc`
- `main/media/track_title.h`
- `main/music/generated_music_job_storage.cc`
- `main/music/generated_music_job_storage.h`
- `main/music/generated_music_storage.cc`
- `main/music/generated_music_storage.h`
- `main/music/music_bridge_client.cc`
- `main/music/music_bridge_client.h`
- `main/music/music_service.cc`
- `main/music/music_service.h`
- `main/notes/notes_core.cc`
- `main/notes/notes_core.h`
- `main/notes/notes_service.cc`
- `main/notes/notes_service.h`
- `main/nsnet3_psram.lf`
- `main/ota/minimal_ota_display.cc`
- `main/ota/minimal_ota_display.h`
- `main/ota/minimal_updater.cc`
- `main/ota/minimal_updater.h`
- `main/ota/partition_switcher.cc`
- `main/ota/partition_switcher.h`
- `main/ota/update_history.h`
- `main/time_offset.cc`
- `main/time_offset.h`
- `main/weather/sun.h`
- `main/weather/weather_secrets.example.h`
- `main/weather/weather_service.cc`
- `main/weather/weather_service.h`
- `partitions/v2/16m_es3c.csv`
- `partitions/v2/16m_fnk0104s.csv`
- `scripts/boot_animation_lifecycle.py`
- `scripts/check_ui_strings.py`
- `scripts/export_firmware.py`
- `scripts/external_i2s_pcm.py`
- `scripts/firmware_release.py`
- `scripts/firmware_version.py`
- `scripts/make_flip_glyphs.py`
- `scripts/make_nav_icons.py`
- `scripts/make_saver_glyphs.py`
- `scripts/radio_binary_codec.py`
- `scripts/tests/fixtures/github_contents_stable.json`
- `scripts/tests/test_boot_animation_lifecycle.py`
- `scripts/tests/test_custom_ota_policy.py`
- `scripts/tests/test_external_i2s_pcm.py`
- `scripts/tests/test_firmware_version.py`
- `scripts/tests/test_mcp_tool_limit.py`
- `scripts/tests/test_media_rate_conversion.py`
- `scripts/tests/test_radio_binary_codec.py`
- `scripts/tests/test_radio_json_framer.py`
- `scripts/tests/test_sd_shuffle_navigation.py`
- `scripts/tests/test_update_history.py`
- `scripts/tests/test_weather_service.py`
- `scripts/weather_service.py`
