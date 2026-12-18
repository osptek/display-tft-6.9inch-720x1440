/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT
 */

/* ESP-GSP industrial panel application: initialize the panel, start the
 * compiled bundle and run the industrial controller. */

#include "esp_gsp_esp_lcd.h"
#include "esp_log.h"
#include "hw_init.h"

#include "bundle_gsp.h"
#include "industrial_ui.h"

#ifndef GSP_RGB888
#define GSP_RGB888 0
#endif

static const char *TAG = "gsp_industrial";

static industrial_ui_t s_state;

static void prepare(esp_gsp_handle_t ui, void *ctx)
{
    *(esp_gsp_err_t *)ctx = industrial_ui_init(ui, &s_state);
}

void app_main(void)
{
    /* Reset the in-cell touch MCU before the panel sends Sleep Out. */
    ESP_ERROR_CHECK(hw_touch_prepare());

    esp_display_present_target_config_t display;
#if GSP_RGB888
    ESP_ERROR_CHECK(hw_lcd_init_mipi(&display, 24));
#else
    ESP_ERROR_CHECK(hw_lcd_init(&display));
#endif

    esp_lcd_touch_handle_t touch = NULL;
    (void)hw_touch_init(&touch);    /* optional: run without touch */

    esp_gsp_handle_t ui;
    esp_gsp_config_t app_config = gsp_bundle_config();
    esp_gsp_esp_lcd_config_t esp_config =
        ESP_GSP_ESP_LCD_CONFIG_INIT();
    esp_config.display = display;
    esp_config.touch = touch;
    esp_gsp_err_t initialized = ESP_GSP_FAIL;
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start_prepared(&app_config, &esp_config,
                    prepare, &initialized, &ui));
    ESP_ERROR_CHECK(initialized);
    ESP_LOGI(TAG, "Industrial panel started, pixel_format=%s",
             GSP_RGB888 ? "RGB888" : "RGB565");
}
