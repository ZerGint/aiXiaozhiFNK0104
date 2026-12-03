// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

// FNK0104B (ES3C28P) uses the same ES8311 audio wiring as FNK0104S. The
// external amplifier (Settings > Sound) sends the speaker to an external
// MAX98357A-compatible amplifier on the same header pins as S:
// I2S1, BCLK GPIO2, WS GPIO21, DATA GPIO14 (driver and its pin defines in
// boards/freenove-fnk0104s/external_i2s_audio_codec.cc / config.h); the
// ES8311 then only records.
#define AUDIO_INPUT_SAMPLE_RATE  24000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

#define AUDIO_I2S_GPIO_MCLK      GPIO_NUM_4
#define AUDIO_I2S_GPIO_BCLK      GPIO_NUM_5
#define AUDIO_I2S_GPIO_DIN       GPIO_NUM_6
#define AUDIO_I2S_GPIO_WS        GPIO_NUM_7
#define AUDIO_I2S_GPIO_DOUT      GPIO_NUM_8
#define AUDIO_CODEC_PA_PIN       GPIO_NUM_1

#define AUDIO_CODEC_I2C_NUM      I2C_NUM_0
#define AUDIO_CODEC_I2C_SCL_PIN  GPIO_NUM_15
#define AUDIO_CODEC_I2C_SDA_PIN  GPIO_NUM_16
#define AUDIO_CODEC_ES8311_ADDR  ES8311_CODEC_DEFAULT_ADDR

// Microphone: ES8311 digital ADC gain (6 dB steps) plus REG17 fine boost.
#define FNK_MIC_INPUT_GAIN_DB     36
#define FNK_MIC_DIGITAL_BOOST_DB  3.0f

#define BOOT_BUTTON_GPIO         GPIO_NUM_0
#define BUILTIN_LED_GPIO         GPIO_NUM_42

// Display: 2.8-inch ILI9341, landscape 320x240.
#define DISPLAY_BACKLIGHT_PIN    GPIO_NUM_45
#define DISPLAY_RST_PIN          GPIO_NUM_NC
#define DISPLAY_SCK_PIN          GPIO_NUM_12
#define DISPLAY_DC_PIN           GPIO_NUM_46
#define DISPLAY_CS_PIN           GPIO_NUM_10
#define DISPLAY_MOSI_PIN         GPIO_NUM_11
#define DISPLAY_MIS0_PIN         GPIO_NUM_13
// A full picture is 153 600 bytes: 61 ms at 20 MHz, 31 ms at 40 MHz. 40 MHz is not checked on a real ES3C28P.
#define DISPLAY_SPI_SCLK_HZ      (40 * 1000 * 1000)

// GPIO10..13 are the IO_MUX pins of SPI2: the display runs on them directly, not through the GPIO matrix.
#define LCD_SPI_HOST             SPI2_HOST
#define LCD_TYPE_ILI9341_SERIAL
#define DISPLAY_WIDTH            320
#define DISPLAY_HEIGHT           240
#define DISPLAY_MIRROR_X         false
#define DISPLAY_MIRROR_Y         false
#define DISPLAY_SWAP_XY          true
#define DISPLAY_INVERT_COLOR     true
#define DISPLAY_RGB_ORDER        LCD_RGB_ELEMENT_ORDER_BGR
#define DISPLAY_OFFSET_X         0
#define DISPLAY_OFFSET_Y         0
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false
#define DISPLAY_SPI_MODE         0

// FT6336 raw coordinates before the landscape transform.
#define TOUCH_I2C_ADDRESS        0x38
#define TOUCH_RESET_PIN          GPIO_NUM_18
#define TOUCH_RAW_X_MAX          240
#define TOUCH_RAW_Y_MAX          320

// The current storage manager uses 1-bit SDMMC on this board family.
#define SDMMC_CLK_PIN            GPIO_NUM_38
#define SDMMC_CMD_PIN            GPIO_NUM_40
#define SDMMC_D0_PIN             GPIO_NUM_39

#endif  // _BOARD_CONFIG_H_
