# SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
#
# SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT
idf_component_register(
    SRCS "hw_lcd_mipi_dsi.c" "hw_touch.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_display_present esp_lcd_touch
    PRIV_REQUIRES esp_lcd esp_hw_support esp_driver_gpio esp_driver_i2c freertos
)
