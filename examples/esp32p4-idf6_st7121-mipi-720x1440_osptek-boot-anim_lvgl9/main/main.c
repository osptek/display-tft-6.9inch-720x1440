#include "esp_err.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_ldo_regulator.h"
#include "esp_clk_tree.h"
#include "esp_lv_adapter.h"
#include "lv_demos.h"
#include "hal/mipi_dsi_host_ll.h"

#include "esp_lcd_st7121.h"
#include "st7121_init_cmds.h"
#include "esp_lcd_touch_st7123.h"

/* EFC 相关 */
#include "lv_efc.h"
#include "esp_lv_fs.h"
#include "esp_mmap_assets.h"
#include "mmap_generate_efc.h"

/* ============ 面板参数 ============ */
#define EXAMPLE_LCD_H_RES       (720)
#define EXAMPLE_LCD_V_RES       (1440)

#if LV_COLOR_DEPTH == 16
#define MIPI_DPI_PX_FORMAT (LCD_COLOR_FMT_RGB565)
#define BSP_LCD_COLOR_DEPTH (16)
#elif LV_COLOR_DEPTH == 24
#define MIPI_DPI_PX_FORMAT (LCD_COLOR_FMT_RGB888)
#define BSP_LCD_COLOR_DEPTH (24)
#endif

#define LCD_LANE_NUM            2
#define LCD_LANE_BITRATE_MBPS   1100

/* ============ 电源 / 背光 / 复位引脚 ============ */
#define EXAMPLE_MIPI_DSI_PHY_PWR_LDO_CHAN        3
#define EXAMPLE_MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV  2500
#define MIPI_PHY_SETTLE_MS      200

#define EXAMPLE_LCD_BK_LIGHT_ON_LEVEL   1
#define EXAMPLE_LCD_BK_LIGHT_OFF_LEVEL  0
#define EXAMPLE_PIN_NUM_BK_LIGHT        4
#define EXAMPLE_PIN_NUM_LCD_RST         5    // 反相：高=复位，低=释放

/* ============ 触摸引脚 ============ */
#define TOUCH_I2C_NUM           I2C_NUM_0
#define TOUCH_I2C_HZ            100000
#define TOUCH_PIN_SDA           GPIO_NUM_7
#define TOUCH_PIN_SCL           GPIO_NUM_8
#define TOUCH_PIN_RST           GPIO_NUM_6  // 反相：高=复位，低=释放
#define TOUCH_PIN_INT           GPIO_NUM_21

/* 旋转与防撕裂（MIPI 默认 TRIPLE_PARTIAL） */
#define EXAMPLE_LV_ROTATION         ESP_LV_ADAPTER_ROTATE_0
#define EXAMPLE_TEAR_AVOID_MODE     ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT_MIPI_DSI

static const char *TAG = "EXAMPLE";

static esp_lcd_panel_handle_t    lcd_panel    = NULL;
static esp_lcd_panel_io_handle_t io_handle    = NULL;
static esp_lcd_touch_handle_t    touch_handle = NULL;

static lv_display_t *lvgl_disp        = NULL;
static lv_indev_t   *lvgl_touch_indev = NULL;

static mmap_assets_handle_t s_assets;
static esp_lv_fs_handle_t   s_fs_handle;
static lv_obj_t            *s_efc_anim;
static lv_timer_t          *s_finish_check_timer = NULL;

/* ================================================================ */
/*                          EFC 资产挂载                             */
/* ================================================================ */
static esp_err_t mount_efc_assets(void)
{
    mmap_assets_config_t cfg = {
        .partition_label = "efc",
        .max_files       = MMAP_EFC_FILES,
        .checksum        = MMAP_EFC_CHECKSUM,
        .flags           = { .mmap_enable = 1 },
    };
    ESP_RETURN_ON_ERROR(mmap_assets_new(&cfg, &s_assets), TAG, "mmap init failed");

    size_t file_count = mmap_assets_get_stored_files(s_assets);
    if (file_count == 0) {
        mmap_assets_del(s_assets);
        return ESP_ERR_NOT_FOUND;
    }

    fs_cfg_t fs_cfg = {
        .fs_letter = 'E',
        .fs_nums   = file_count,
        .fs_assets = s_assets,
    };
    ESP_RETURN_ON_ERROR(esp_lv_adapter_fs_mount(&fs_cfg, &s_fs_handle), TAG, "fs mount failed");
    ESP_LOGI(TAG, "EFC assets mounted on drive E:");
    return ESP_OK;
}

static void efc_finish_check_cb(lv_timer_t *timer)
{
    if (!timer) return;

    lv_obj_t *efc_anim = (lv_obj_t *)lv_timer_get_user_data(timer);
    if (!efc_anim || !lv_efc_is_loaded(efc_anim)) return;

    int32_t current = lv_efc_get_current_frame(efc_anim);
    int32_t total   = lv_efc_get_total_frames(efc_anim);
    bool loop       = lv_efc_get_loop_enabled(efc_anim);

    if (!loop && (current >= total - 1 || current < 0)) {
        ESP_LOGI(TAG, "EFC播放完成，启动 lv_demo_widgets");
        lv_timer_delete(timer);
        s_finish_check_timer = NULL;
        if (s_efc_anim) {
            lv_obj_delete(s_efc_anim);
            s_efc_anim = NULL;
        }
        lv_demo_widgets();
    }
}

static void start_efc_player(lv_display_t *disp)
{
    if (esp_lv_adapter_lock(-1) != ESP_OK) return;

    lv_obj_t *screen = lv_disp_get_scr_act(disp);
    s_efc_anim = lv_efc_create(screen);
    lv_obj_align(s_efc_anim, LV_ALIGN_CENTER, 0, 0);

    const char *file_name = mmap_assets_get_name(s_assets, 0);
    if (file_name) {
        char path[64];
        snprintf(path, sizeof(path), "E:%s", file_name);
        lv_efc_set_src(s_efc_anim, path);
        if (lv_efc_is_loaded(s_efc_anim)) {
            lv_efc_set_frame_delay(s_efc_anim, 20);
            lv_efc_set_loop_enabled(s_efc_anim, false);
            s_finish_check_timer = lv_timer_create(efc_finish_check_cb, 100, s_efc_anim);
        } else {
            ESP_LOGW(TAG, "EFC load failed");
        }
    } else {
        ESP_LOGW(TAG, "No EFC file found");
    }
    esp_lv_adapter_unlock();
}

static void efc_player_task(void *arg)
{
    lv_display_t *disp = (lv_display_t *)arg;
    start_efc_player(disp);
    vTaskDelete(NULL);
}

/* ================================================================ */
/*                            LCD 硬件辅助                            */
/* ================================================================ */
static void bsp_enable_dsi_phy_power(void)
{
    esp_ldo_channel_handle_t ldo = NULL;
    esp_ldo_channel_config_t cfg = {
        .chan_id    = EXAMPLE_MIPI_DSI_PHY_PWR_LDO_CHAN,
        .voltage_mv = EXAMPLE_MIPI_DSI_PHY_PWR_LDO_VOLTAGE_MV,
    };
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(&cfg, &ldo));
    vTaskDelay(pdMS_TO_TICKS(MIPI_PHY_SETTLE_MS));
    ESP_LOGI(TAG, "MIPI DPHY 2.5V on");
}

static void bsp_init_backlight(void)
{
    gpio_config_t bk = {
        .mode         = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << EXAMPLE_PIN_NUM_BK_LIGHT,
    };
    ESP_ERROR_CHECK(gpio_config(&bk));
}

static void bsp_set_backlight(uint32_t level)
{
    gpio_set_level(EXAMPLE_PIN_NUM_BK_LIGHT, level);
}

/* 关键：手动用正确极性复位面板（高=复位，低=释放）。
 * 因为官方驱动的 reset_gpio_num 会被设为 -1，驱动不会碰这个脚。*/
static void bsp_lcd_reset_inverted(void)
{
    gpio_config_t rst = {
        .mode         = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << EXAMPLE_PIN_NUM_LCD_RST,
    };
    ESP_ERROR_CHECK(gpio_config(&rst));
    gpio_set_level(EXAMPLE_PIN_NUM_LCD_RST, 1);   // 高 = 复位
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(EXAMPLE_PIN_NUM_LCD_RST, 0);   // 低 = 释放
    vTaskDelay(pdMS_TO_TICKS(200));
}

static void bsp_touch_hw_reset(bool inverted)
{
    gpio_config_t rst = {
        .mode         = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << TOUCH_PIN_RST,
    };
    ESP_ERROR_CHECK(gpio_config(&rst));
    gpio_set_level(TOUCH_PIN_RST, inverted ? 1 : 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(TOUCH_PIN_RST, inverted ? 0 : 1);
    vTaskDelay(pdMS_TO_TICKS(200));
}

/* ================================================================ */
/*                    LCD 初始化（使用 esp_lcd_st7121）               */
/* ================================================================ */
static esp_err_t app_lcd_init(void)
{
    esp_err_t ret = ESP_OK;

    bsp_enable_dsi_phy_power();
    bsp_init_backlight();
    bsp_set_backlight(EXAMPLE_LCD_BK_LIGHT_OFF_LEVEL);

    // 根据防撕裂模式与旋转计算所需帧缓冲数量
    uint8_t num_fbs = esp_lv_adapter_get_required_frame_buffer_count(
        EXAMPLE_TEAR_AVOID_MODE, EXAMPLE_LV_ROTATION);


    /* 1) DSI 总线 */
    esp_lcd_dsi_bus_handle_t mipi_dsi_bus = NULL;
    esp_lcd_dsi_bus_config_t bus_cfg = {
        .bus_id             = 0,
        .num_data_lanes     = LCD_LANE_NUM,
        .lane_bit_rate_mbps = LCD_LANE_BITRATE_MBPS,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &mipi_dsi_bus), err, TAG, "dsi bus");

    /* 2) DBI IO（命令/参数通道）*/
    esp_lcd_dbi_io_config_t dbi_cfg = ST7121_PANEL_IO_DBI_CONFIG();
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_dbi(mipi_dsi_bus, &dbi_cfg, &io_handle), err, TAG, "dbi io");

    /* 3) 手动反相复位。必须在 new_panel_st7121 之前，
     *    因为驱动内部会立刻尝试读 ID，复位不到位就会超时。*/
    bsp_lcd_reset_inverted();

    /* 4) v6.1 的 DPI 配置宏。*/
    esp_lcd_dpi_panel_config_t dpi_config = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = 84,
        .virtual_channel = 0,
        .in_color_format = MIPI_DPI_PX_FORMAT,
        .num_fbs = num_fbs,
        .video_timing = {
            .h_size = EXAMPLE_LCD_H_RES,
            .v_size = EXAMPLE_LCD_V_RES,
            .hsync_back_porch = 40,
            .hsync_pulse_width = 2,
            .hsync_front_porch = 40,
            .vsync_back_porch = 25,
            .vsync_pulse_width = 2,
            .vsync_front_porch = 280,
        },
    };

    /* 5) vendor_config：传入 DSI 总线、DPI 配置和自定义初始化序列 */
    st7121_vendor_config_t vendor_config = {
        .init_cmds      = lcd_init_cmds,        // 你的 ST7121P 序列
        .init_cmds_size = lcd_init_cmds_size,
        .mipi_config = {
            .dsi_bus    = mipi_dsi_bus,
            .dpi_config = &dpi_config,
        },
    };

    /* 6) panel 设备配置。关键：reset_gpio_num 设为 -1，驱动不会操作复位脚，
     *    避免用错误极性把面板“释放”掉。*/
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num  = -1,                  // 关键：不交给驱动复位
        .rgb_ele_order   = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel  = BSP_LCD_COLOR_DEPTH,
        .vendor_config   = &vendor_config,
    };

    /* 7) 创建 ST7121 面板。此时驱动会读 ID，面板已被正确复位，应该能成功。*/
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_st7121(io_handle, &panel_config, &lcd_panel),
                      err, TAG, "st7121 panel");

    /* 8) 驱动内部的 reset 因为 reset_gpio_num=-1 会直接返回，不会干扰面板状态。*/
    ESP_GOTO_ON_ERROR(esp_lcd_panel_reset(lcd_panel), err, TAG, "panel reset");

    /* 9) 发送初始化序列并打开显示 */
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(lcd_panel), err, TAG, "panel init");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_disp_on_off(lcd_panel, true), err, TAG, "disp on");

    bsp_set_backlight(EXAMPLE_LCD_BK_LIGHT_ON_LEVEL);
    ESP_LOGI(TAG, "LCD initialized with esp_lcd_st7121 driver");
    return ret;

err:
    if (lcd_panel) {
        esp_lcd_panel_del(lcd_panel);
        lcd_panel = NULL;
    }
    return ret;
}

/* ================================================================ */
/*                            触摸初始化                             */
/* ================================================================ */
static esp_err_t app_touch_init(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port   = TOUCH_I2C_NUM,
        .scl_io_num = TOUCH_PIN_SCL,
        .sda_io_num = TOUCH_PIN_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    esp_err_t err = i2c_master_probe(bus, ESP_LCD_TOUCH_IO_I2C_ST7123_ADDRESS, 20);
    ESP_LOGI(TAG, "I2C 0x%02X probe: %s",
             ESP_LCD_TOUCH_IO_I2C_ST7123_ADDRESS, esp_err_to_name(err));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "触摸无应答 (SDA=%d SCL=%d)",
                 gpio_get_level(TOUCH_PIN_SDA), gpio_get_level(TOUCH_PIN_SCL));
        return ESP_FAIL;
    }

    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_ST7123_CONFIG();
    tp_io_cfg.dev_addr     = ESP_LCD_TOUCH_IO_I2C_ST7123_ADDRESS;
    tp_io_cfg.scl_speed_hz = TOUCH_I2C_HZ;
    esp_lcd_panel_io_handle_t tp_io = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(bus, &tp_io_cfg, &tp_io));

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = EXAMPLE_LCD_H_RES,
        .y_max = EXAMPLE_LCD_V_RES,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .levels = { .reset = 0, .interrupt = 0 },
        .flags  = { .swap_xy = 0, .mirror_x = 0, .mirror_y = 0 },
    };

    err = esp_lcd_touch_new_i2c_st7123(tp_io, &tp_cfg, &touch_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "touch init failed: %s", esp_err_to_name(err));
        return err;
    }
    return ESP_OK;
}

/* ================================================================ */
/*                        LVGL / esp_lv_adapter                       */
/* ================================================================ */
static esp_err_t app_lvgl_init(void)
{
    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    ESP_RETURN_ON_ERROR(esp_lv_adapter_init(&adapter_cfg), TAG, "adapter init failed");

    esp_lv_adapter_display_config_t disp_cfg = ESP_LV_ADAPTER_DISPLAY_MIPI_DEFAULT_CONFIG(
        lcd_panel,
        io_handle,
        EXAMPLE_LCD_H_RES,
        EXAMPLE_LCD_V_RES,
        EXAMPLE_LV_ROTATION
    );
    disp_cfg.tear_avoid_mode = EXAMPLE_TEAR_AVOID_MODE;

    lvgl_disp = esp_lv_adapter_register_display(&disp_cfg);
    if (lvgl_disp == NULL) {
        ESP_LOGE(TAG, "esp_lv_adapter_register_display failed");
        return ESP_FAIL;
    }

    lv_obj_t *default_scr = lv_disp_get_scr_act(lvgl_disp);
    if (default_scr) {
        lv_obj_remove_style_all(default_scr);
        lv_obj_set_style_bg_color(default_scr, lv_color_black(), LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(default_scr, LV_OPA_COVER, LV_STATE_DEFAULT);
        lv_obj_set_size(default_scr, LV_PCT(100), LV_PCT(100));
    }

    if (touch_handle) {
        esp_lv_adapter_touch_config_t touch_cfg =
            ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(lvgl_disp, touch_handle);
        lvgl_touch_indev = esp_lv_adapter_register_touch(&touch_cfg);
        if (lvgl_touch_indev == NULL) {
            ESP_LOGW(TAG, "esp_lv_adapter_register_touch failed");
        }
    }

    ESP_RETURN_ON_ERROR(esp_lv_adapter_start(), TAG, "adapter start failed");
    return ESP_OK;
}

/* ================================================================ */
/*                               入口                                */
/* ================================================================ */
void app_main(void)
{
    bsp_touch_hw_reset(true);

    ESP_ERROR_CHECK(app_lcd_init());

    if (app_touch_init() != ESP_OK) {
        ESP_LOGW(TAG, "触摸初始化失败，继续无触摸运行");
    }

    ESP_ERROR_CHECK(app_lvgl_init());

    ESP_ERROR_CHECK(mount_efc_assets());
    xTaskCreatePinnedToCore(efc_player_task, "efc_player",
                            16384, lvgl_disp, 5, NULL, 0);

    ESP_LOGI(TAG, "系统运行中，等待 EFC 播放完成后进入 widgets demo...");
}