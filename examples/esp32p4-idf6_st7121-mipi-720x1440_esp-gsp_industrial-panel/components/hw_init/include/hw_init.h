/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT
 */

/* ESP32-P4 bring-up for the 6.9" 720x1440 ST7121P incell MIPI-DSI panel
 * with ST7123 in-cell touch (OSPTEK YDP690TE001-V1). */

#pragma once

#include "esp_err.h"
#include "esp_display_present_config.h"
#include "esp_lcd_touch.h"
#include "sdkconfig.h"

/* Panel rotation selected in menuconfig (Example HW Init). The macro
 * expands to esp_display_present_rotation_t enumerators from the
 * display-present target contract. */
#if CONFIG_EXAMPLE_DISPLAY_ROTATION_90
#define HW_DISPLAY_ROTATION ESP_DISPLAY_PRESENT_ROTATE_90
#elif CONFIG_EXAMPLE_DISPLAY_ROTATION_180
#define HW_DISPLAY_ROTATION ESP_DISPLAY_PRESENT_ROTATE_180
#elif CONFIG_EXAMPLE_DISPLAY_ROTATION_270
#define HW_DISPLAY_ROTATION ESP_DISPLAY_PRESENT_ROTATE_270
#else
#define HW_DISPLAY_ROTATION ESP_DISPLAY_PRESENT_ROTATE_0
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* 6.9" 720x1440 ST7121P incell panel with ST7123 touch. */
#define HW_LCD_H_RES       720
#define HW_LCD_V_RES       1440
/* Adapter board GPIOs: LCD_RST and TP_RST are inverted by MOSFETs. */
#define HW_LCD_RST_GPIO    5
#define HW_LCD_BK_GPIO     4
#define HW_TOUCH_RST_GPIO  6

/**
 * Brings the ST7121P MIPI-DSI panel up and returns its present target.
 */
esp_err_t hw_lcd_init(
    esp_display_present_target_config_t *out_target_config);

/** MIPI-DPI variant with an explicit panel input depth. RGB565 uses 16 and
 *  RGB888 uses 24; the compiled scene profile must match. */
esp_err_t hw_lcd_init_mipi(
    esp_display_present_target_config_t *out_target_config,
    uint8_t bits_per_pixel);

/** Release the panel, DPI, DBI, DSI bus and PHY regulator in order.
 *  Stop and detach the presenter first. Partial cleanup can be retried. */
esp_err_t hw_lcd_deinit_mipi(void);

/**
 * Resets the in-cell touch MCU before panel bring-up. The ST7123 touch MCU
 * must be reset before the panel leaves sleep so it starts scanning once the
 * display sends Sleep Out.
 */
esp_err_t hw_touch_prepare(void);

/**
 * Brings the ST7123 touch controller up. Returns ESP_ERR_NOT_FOUND when the
 * controller does not respond (the application runs without touch).
 */
esp_err_t hw_touch_init(esp_lcd_touch_handle_t *out_touch);

#ifdef __cplusplus
}
#endif
