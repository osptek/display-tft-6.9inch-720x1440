/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT
 */

#include "hw_init.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_clk_tree.h"
#include "esp_private/esp_clk_tree_common.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_st7121.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hw_lcd_frame_buffers.h"
#include "st7121_init_cmds.h"

static const char *TAG = "hw_lcd";

#define LDO_MIPI_CHAN 3
#define LDO_MIPI_VOLTAGE_MV 2500
#define MIPI_PHY_SETTLE_MS 200

#define LCD_LANE_NUM 2
#define LCD_LANE_BITRATE_MBPS 1100
#define LCD_DPI_CLK_MHZ 84
#define LCD_DPI_CLK_HZ (LCD_DPI_CLK_MHZ * 1000 * 1000)

static struct {
    esp_ldo_channel_handle_t phy;
    esp_lcd_dsi_bus_handle_t bus;
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_handle_t panel;
    bool apll_acquired;
} s_display;

static esp_err_t backlight_init(void)
{
    const gpio_config_t bk = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << HW_LCD_BK_GPIO,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&bk), TAG, "configure backlight GPIO");
    return gpio_set_level(HW_LCD_BK_GPIO, 0);
}

static esp_err_t panel_hw_reset_inverted(void)
{
    const gpio_config_t rst = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << HW_LCD_RST_GPIO,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "configure LCD reset GPIO");
    /* The adapter board inverts LCD_RST: high asserts reset, low releases. */
    ESP_RETURN_ON_ERROR(gpio_set_level(HW_LCD_RST_GPIO, 1), TAG, "assert LCD reset");
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_RETURN_ON_ERROR(gpio_set_level(HW_LCD_RST_GPIO, 0), TAG, "release LCD reset");
    vTaskDelay(pdMS_TO_TICKS(200));
    return ESP_OK;
}

esp_err_t hw_lcd_deinit_mipi(void)
{
    if (s_display.panel != NULL) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_del(s_display.panel), TAG, "delete panel");
        s_display.panel = NULL;
    }
    if (s_display.io != NULL) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_del(s_display.io), TAG, "delete DBI IO");
        s_display.io = NULL;
    }
    if (s_display.bus != NULL) {
        ESP_RETURN_ON_ERROR(esp_lcd_del_dsi_bus(s_display.bus), TAG, "delete DSI bus");
        s_display.bus = NULL;
    }
    if (s_display.apll_acquired) {
        ESP_RETURN_ON_ERROR(esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, false),
                            TAG, "release APLL");
        s_display.apll_acquired = false;
    }
    if (s_display.phy != NULL) {
        ESP_RETURN_ON_ERROR(esp_ldo_release_channel(s_display.phy), TAG, "release MIPI LDO");
        s_display.phy = NULL;
    }
    return ESP_OK;
}

esp_err_t hw_lcd_init_mipi(
    esp_display_present_target_config_t *out_target_config,
    uint8_t bits_per_pixel)
{
    ESP_RETURN_ON_FALSE(out_target_config != NULL &&
                        (bits_per_pixel == 16 || bits_per_pixel == 24),
                        ESP_ERR_INVALID_ARG, TAG,
                        "MIPI target and 16 or 24 bpp input depth required");
    ESP_RETURN_ON_FALSE(s_display.phy == NULL, ESP_ERR_INVALID_STATE, TAG,
                        "Release the previous MIPI display before initializing another");
    ESP_LOGI(TAG, "Initialize ST7121P MIPI-DSI panel (%dx%d, %u bpp, %u fbs)",
             HW_LCD_H_RES, HW_LCD_V_RES, (unsigned)bits_per_pixel,
             (unsigned)HW_LCD_FRAME_BUFFERS);
    esp_err_t ret;
    esp_ldo_channel_config_t ldo_config = {
        .chan_id = LDO_MIPI_CHAN,
        .voltage_mv = LDO_MIPI_VOLTAGE_MV,
    };
    ESP_GOTO_ON_ERROR(esp_ldo_acquire_channel(&ldo_config, &s_display.phy),
                      fail, TAG, "MIPI LDO");
    vTaskDelay(pdMS_TO_TICKS(MIPI_PHY_SETTLE_MS));

    ESP_GOTO_ON_ERROR(backlight_init(), fail, TAG, "backlight GPIO");

    esp_lcd_dsi_bus_config_t bus_config = {
        .bus_id = 0,
        .num_data_lanes = LCD_LANE_NUM,
        .lane_bit_rate_mbps = LCD_LANE_BITRATE_MBPS,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_dsi_bus(&bus_config, &s_display.bus),
                      fail, TAG, "DSI bus");

    esp_lcd_dbi_io_config_t dbi_config = ST7121_PANEL_IO_DBI_CONFIG();
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_dbi(s_display.bus, &dbi_config, &s_display.io),
                      fail, TAG, "DBI IO");

    /* Reset before creating the panel: the driver cannot drive this inverted
     * reset line, and the TDDI touch MCU expects the same power/reset order. */
    ESP_GOTO_ON_ERROR(panel_hw_reset_inverted(), fail, TAG, "LCD reset");

    /* PLL_F240M only divides by an integer (80MHz for 84MHz), which would
     * force IDF to shrink hfp and htotal. Use APLL to produce 84MHz exactly
     * and keep the panel's native 60Hz timing intact. */
    ESP_GOTO_ON_ERROR(esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, true),
                      fail, TAG, "enable APLL");
    s_display.apll_acquired = true;
    uint32_t apll_hz = 0;
    ESP_GOTO_ON_ERROR(esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL,
                      LCD_DPI_CLK_HZ, &apll_hz),
                      fail, TAG, "configure APLL");
    ESP_LOGI(TAG, "DPI clock source APLL: %lu Hz", (unsigned long)apll_hz);

    /* ST7121P 720x1440 @60Hz timing (2+40+720+40) x (2+25+1440+280). */
    esp_lcd_dpi_panel_config_t dpi_config = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_APLL,
        .dpi_clock_freq_mhz = LCD_DPI_CLK_MHZ,
        .in_color_format = bits_per_pixel == 24 ?
        LCD_COLOR_FMT_RGB888 : LCD_COLOR_FMT_RGB565,
        .num_fbs = HW_LCD_FRAME_BUFFERS,
        .video_timing = {
            .h_size = HW_LCD_H_RES,
            .v_size = HW_LCD_V_RES,
            .hsync_pulse_width = 2,
            .hsync_back_porch = 40,
            .hsync_front_porch = 40,
            .vsync_pulse_width = 2,
            .vsync_back_porch = 25,
            .vsync_front_porch = 280,
        },
    };
    st7121_vendor_config_t vendor_config = {
        .init_cmds = hw_st7121_init_cmds,
        .init_cmds_size = (uint16_t)hw_st7121_init_cmds_size,
        .mipi_config = {
            .dsi_bus = s_display.bus,
            .dpi_config = &dpi_config,
        },
    };
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = GPIO_NUM_NC,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = bits_per_pixel,
        .vendor_config = &vendor_config,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_st7121(s_display.io, &panel_config,
                      &s_display.panel),
                      fail, TAG, "panel");
    /* The DPI panel now holds its own APLL reference. Drop the temporary one
     * taken to program the frequency before the panel driver sampled it. */
    ESP_GOTO_ON_ERROR(esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, false),
                      fail, TAG, "release temporary APLL reference");
    s_display.apll_acquired = false;
    ESP_GOTO_ON_ERROR(esp_lcd_panel_reset(s_display.panel), fail, TAG, "reset");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(s_display.panel), fail, TAG, "init");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_disp_on_off(s_display.panel, true),
                      fail, TAG, "display on");
    ESP_GOTO_ON_ERROR(gpio_set_level(HW_LCD_BK_GPIO, 1), fail, TAG, "backlight on");

    *out_target_config = (esp_display_present_target_config_t) {
        .hw = {
            .panel = s_display.panel,
            .panel_type = ESP_DISPLAY_PRESENT_PANEL_MIPI_DSI,
            .input_pixel_format = bits_per_pixel == 24
            ? ESP_DISPLAY_PRESENT_PIXEL_FORMAT_RGB888
            : ESP_DISPLAY_PRESENT_PIXEL_FORMAT_RGB565,
            .rotation = HW_DISPLAY_ROTATION,
        },
        .fb = {
            .mode = HW_LCD_FRAME_BUFFER_MODE,
        },
    };
    return ESP_OK;

fail:
    if (hw_lcd_deinit_mipi() != ESP_OK) {
        return ESP_ERR_NOT_FINISHED;
    }
    return ret;
}

esp_err_t hw_lcd_init(
    esp_display_present_target_config_t *out_target_config)
{
    return hw_lcd_init_mipi(out_target_config, 16);
}
