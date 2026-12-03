// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

#define AUDIO_INPUT_SAMPLE_RATE  24000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000
#define EXTERNAL_I2S_OUTPUT_SAMPLE_RATE 48000

// Audio I2S
#define AUDIO_I2S_GPIO_MCLK      GPIO_NUM_4
#define AUDIO_I2S_GPIO_BCLK      GPIO_NUM_5
#define AUDIO_I2S_GPIO_DIN       GPIO_NUM_6
#define AUDIO_I2S_GPIO_WS        GPIO_NUM_7
#define AUDIO_I2S_GPIO_DOUT      GPIO_NUM_8
#define AUDIO_CODEC_PA_PIN       GPIO_NUM_1

// Audio I2C
#define AUDIO_CODEC_I2C_NUM      I2C_NUM_0
#define AUDIO_CODEC_I2C_SCL_PIN  GPIO_NUM_15
#define AUDIO_CODEC_I2C_SDA_PIN  GPIO_NUM_16
#define AUDIO_CODEC_ES8311_ADDR  ES8311_CODEC_DEFAULT_ADDR

// Microphone: ES8311 digital ADC gain (6 dB steps) plus REG17 fine boost.
#define FNK_MIC_INPUT_GAIN_DB     36
#define FNK_MIC_DIGITAL_BOOST_DB  3.0f

// Optional external I2S speaker (MAX98357A-compatible)
#define EXTERNAL_I2S_PORT         1
#define EXTERNAL_I2S_BCLK_PIN     GPIO_NUM_2
#define EXTERNAL_I2S_WS_PIN       GPIO_NUM_21
#define EXTERNAL_I2S_DATA_PIN     GPIO_NUM_14
// Optional external I2S MEMS microphone (INMP441-compatible, L/R to GND): SCK
// and WS shared with the amplifier above, its data on IO3 of the IO header
// (strapping pin, ignored while eFuse STRAP_JTAG_SEL is not burnt).
#define EXTERNAL_I2S_MIC_DATA_PIN GPIO_NUM_3
#define EXTERNAL_I2S_MIC_GAIN_DB  6

// Buttons & Built-in LED
#define BOOT_BUTTON_GPIO         GPIO_NUM_0
#define BUILTIN_LED_GPIO         GPIO_NUM_42

// Display (ST7796 4.0" IPS 320x480)
#define DISPLAY_BACKLIGHT_PIN    GPIO_NUM_45
#define DISPLAY_RST_PIN          GPIO_NUM_NC
#define DISPLAY_SCK_PIN          GPIO_NUM_12
#define DISPLAY_DC_PIN           GPIO_NUM_46
#define DISPLAY_CS_PIN           GPIO_NUM_10
#define DISPLAY_MOSI_PIN         GPIO_NUM_11
#define DISPLAY_MIS0_PIN         GPIO_NUM_13
// A full picture takes 123 ms at 20 MHz and 61 ms at 40 MHz: the clock limits how smooth lists and the avatar look.
// 80 MHz needs the IO_MUX pins of SPI2 (GPIO10..13 are FSPI); the GPIO matrix of SPI3 is limited to 40 MHz.
// A full picture takes 61 ms at 40 MHz and 31 ms at 80 MHz. Checked on a real ES3C40P.
#define DISPLAY_SPI_SCLK_HZ      (80 * 1000 * 1000)

#define LCD_SPI_HOST             SPI2_HOST

#define LCD_TYPE_ST7796_SERIAL
#define DISPLAY_WIDTH            480
#define DISPLAY_HEIGHT           320
#define DISPLAY_MIRROR_X         false
#define DISPLAY_MIRROR_Y         false
#define DISPLAY_SWAP_XY          true
#define DISPLAY_INVERT_COLOR     true
#define DISPLAY_RGB_ORDER        LCD_RGB_ELEMENT_ORDER_BGR
#define DISPLAY_OFFSET_X         0
#define DISPLAY_OFFSET_Y         0
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false
#define DISPLAY_SPI_MODE         0

// SD Card (SDMMC 1-bit mode: official FNK0104S schematic)
#define SDMMC_CLK_PIN            GPIO_NUM_38
#define SDMMC_CMD_PIN            GPIO_NUM_40
#define SDMMC_D0_PIN             GPIO_NUM_39

#endif  // _BOARD_CONFIG_H_
