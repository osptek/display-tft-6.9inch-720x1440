/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT
 */

#include "hw_init.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_lcd_touch_st7123.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "hw_touch";

#define TOUCH_I2C_SPEED_HZ 100000
#define TOUCH_I2C_SDA_GPIO 7
#define TOUCH_I2C_SCL_GPIO 8

/* ST7123 reports native panel coordinates (720x1440 portrait). ESP-GSP's
 * esp_lcd integration maps these physical samples into the logical render
 * orientation with the display target rotation
 * (lcd_poll_touch_frame -> gsp_esp_lcd_display_map_pointer ->
 * esp_display_presenter_map_point), so this BSP must pass them through
 * unchanged. Applying the display rotation here as well would rotate touch
 * twice and desynchronize it from the screen. Only board-level mounting
 * corrections (mirror/swap relative to the panel scan direction) belong in
 * the touch configuration. */

esp_err_t hw_touch_prepare(void)
{
    const gpio_config_t rst = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << HW_TOUCH_RST_GPIO,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "configure touch reset GPIO");
    /* Board inverts TP_RST: high asserts reset, low releases it. */
    ESP_RETURN_ON_ERROR(gpio_set_level(HW_TOUCH_RST_GPIO, 1), TAG, "assert touch reset");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(gpio_set_level(HW_TOUCH_RST_GPIO, 0), TAG, "release touch reset");
    vTaskDelay(pdMS_TO_TICKS(200));
    return ESP_OK;
}

esp_err_t hw_touch_init(esp_lcd_touch_handle_t *out_touch)
{
    ESP_LOGI(TAG, "Initializing in-cell touch controller (ST7123)");

    i2c_master_bus_handle_t bus;
    const i2c_master_bus_config_t bus_config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = TOUCH_I2C_SDA_GPIO,
        .scl_io_num = TOUCH_I2C_SCL_GPIO,
        .i2c_port = I2C_NUM_0,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, &bus), TAG,
                        "I2C bus");

    esp_lcd_panel_io_i2c_config_t io_config =
        ESP_LCD_TOUCH_IO_I2C_ST7123_CONFIG();
    io_config.scl_speed_hz = TOUCH_I2C_SPEED_HZ;
    esp_lcd_panel_io_handle_t io;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &io_config, &io),
                        TAG, "touch io");

    const esp_lcd_touch_config_t touch_config = {
        .x_max = HW_LCD_H_RES,
        .y_max = HW_LCD_V_RES,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    esp_err_t ret = esp_lcd_touch_new_i2c_st7123(io, &touch_config,
                    out_touch);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "ST7123 not responding; running without touch");
        esp_lcd_panel_io_del(io);
        return ESP_ERR_NOT_FOUND;
    }
    return ESP_OK;
}
