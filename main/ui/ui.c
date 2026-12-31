#include "ui.h"
#include "esp_app_desc.h"
#include "lvgl.h"
#include "app_config.h"
#include "health_monitor.h"
#include "data_manager.h"
#include "bios_config.h"
#include "board_config.h"
#include "hal_i2c.h"
#include "hal_spi.h"
#include "hal_adc.h"
#include "display.h"
#include "touch.h"
#include "wifi_service.h"
#include "ota_service.h"
#include "module_ota_service.h"
#include "module_manager.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

#define COLOR_BG        0x0B1220
#define COLOR_CARD      0x172337
#define COLOR_TEAL      0x2DD4BF
#define COLOR_WHITE     0xF8FAFC
#define COLOR_MUTED     0x94A3B8
#define COLOR_TEMP      0xFB923C
#define COLOR_PRESSURE  0x38BDF8
#define COLOR_HUMIDITY  0x22D3EE
#define COLOR_AIR       0xA78BFA
#define COLOR_SOIL      0x4ADE80
#define COLOR_ERROR     0xF87171

#define PAGE_COUNT 4

static const char *TAG = "UI";

static int current_page = 0;

typedef enum
{
    SCREEN_HOME,
    SCREEN_BIOS,
    SCREEN_WIFI,
    SCREEN_OTA,
    SCREEN_SETTINGS,
    SCREEN_DASHBOARD,
    SCREEN_BMP280,
    SCREEN_DHT11,
    SCREEN_ENS160,
    SCREEN_MQ135,
    SCREEN_MQ4,
    SCREEN_SOIL
} ui_screen_t;

static ui_screen_t current_screen = SCREEN_HOME;

/* Active dashboard card label pointers */
typedef struct
{
    lv_obj_t *status;
    lv_obj_t *line1;
    lv_obj_t *line2;
} sensor_card_refs_t;

static sensor_card_refs_t card_top = {0};
static sensor_card_refs_t card_bottom = {0};

/* Active detail screen label pointers (reused across all 6 detail views) */
static lv_obj_t *detail_primary_val = NULL;
static lv_obj_t *detail_secondary_val = NULL;
static lv_obj_t *detail_tertiary_val = NULL;
static lv_obj_t *detail_status_label = NULL;

/* ENS160 two-page detail view state (GUI-only, Core 1) */
static uint8_t s_ens_page = 0; /* 0 = Overview, 1 = Diagnostics */
static uint8_t s_ens_hist_count = 0;
static lv_obj_t *s_ens_page_overview = NULL;
static lv_obj_t *s_ens_page_diag = NULL;
static lv_obj_t *s_ens_page_btn = NULL;
static lv_obj_t *s_ens_aqi_cat_lbl = NULL;
static lv_obj_t *s_ens_tvoc_card = NULL;
static lv_obj_t *s_ens_eco2_card = NULL;
static lv_obj_t *s_ens_chart = NULL;
static lv_obj_t *s_ens_no_data_lbl = NULL;
static lv_chart_series_t *s_ens_tvoc_series = NULL;
static lv_chart_series_t *s_ens_eco2_series = NULL;
static lv_obj_t *s_ens_rs_lbl[4] = { NULL, NULL, NULL, NULL };
static lv_obj_t *s_ens_mode_lbl = NULL;
static lv_obj_t *s_ens_valid_lbl = NULL;
static lv_obj_t *s_ens_status_bar = NULL;
/* Active OTA screen widget pointers */
static lv_obj_t *s_ota_slot_lbl = NULL;
static lv_obj_t *s_ota_state_lbl = NULL;
static lv_obj_t *s_ota_notes_lbl = NULL;
static lv_obj_t *s_ota_progress_bar = NULL;
static lv_obj_t *s_ota_progress_lbl = NULL;
static lv_obj_t *s_ota_check_btn = NULL;
static lv_obj_t *s_ota_install_btn = NULL;
static lv_obj_t *s_ota_back_btn = NULL;
static lv_obj_t *s_ota_mode_btn = NULL;
static lv_obj_t *s_ota_mode_lbl = NULL;
static bool s_ota_module_mode = false;

static void ui_render_dashboard(void);
void ui_show_settings(void);

/* ========================================
 * COMMON UI HELPERS
 * ======================================== */

static lv_obj_t *ui_create_label(
    lv_obj_t *parent,
    const char *text,
    const lv_font_t *font,
    uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

static void ui_clear_refs(void)
{
    card_top.status = NULL;
    card_top.line1 = NULL;
    card_top.line2 = NULL;

    card_bottom.status = NULL;
    card_bottom.line1 = NULL;
    card_bottom.line2 = NULL;

    detail_primary_val = NULL;
    detail_secondary_val = NULL;
    detail_tertiary_val = NULL;
    detail_status_label = NULL;
s_ens_hist_count = 0;
s_ens_page_overview = NULL;
s_ens_page_diag = NULL;
s_ens_page_btn = NULL;
s_ens_aqi_cat_lbl = NULL;
s_ens_tvoc_card = NULL;
s_ens_eco2_card = NULL;
s_ens_chart = NULL;
s_ens_no_data_lbl = NULL;
s_ens_tvoc_series = NULL;
s_ens_eco2_series = NULL;
for (int i = 0; i < 4; i++) { s_ens_rs_lbl[i] = NULL; }
s_ens_mode_lbl = NULL;
s_ens_valid_lbl = NULL;
s_ens_status_bar = NULL;
}

static lv_obj_t *ui_prepare_screen(void)
{
    lv_obj_t *screen = lv_screen_active();
    ui_clear_refs();

    lv_obj_clean(screen);
    lv_obj_set_scrollable(screen, false);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    return screen;
}

static lv_obj_t *ui_create_button(
    lv_obj_t *parent,
    const char *text,
    int width,
    int height,
    lv_event_cb_t callback)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x0D9488), 0);
    lv_obj_set_style_radius(button, 16, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);

    lv_obj_t *label = ui_create_label(
        button,
        text,
        &lv_font_montserrat_16,
        COLOR_WHITE
    );
    lv_obj_center(label);

    if (callback != NULL)
    {
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);
    }

    return button;
}

static uint32_t get_state_color(module_state_t state)
{
    switch (state)
    {
        case MODULE_RUNNING:
            return COLOR_SOIL;
        case MODULE_DEGRADED:
        case MODULE_RECOVERING:
        case MODULE_INITIALIZING:
            return COLOR_TEMP;
        case MODULE_OFFLINE:
        case MODULE_FAILED:
            return COLOR_ERROR;
        default:
            return COLOR_MUTED;
    }
}

static void apply_module_status(lv_obj_t *label, module_id_t mod, const char *prefix)
{
    if (label == NULL)
    {
        return;
    }

    module_health_t health = {0};
    if (health_monitor_get_health(mod, &health) != ESP_OK)
    {
        return;
    }

    const char *state_str = health_monitor_get_state_name(health.state);
    if (prefix != NULL)
    {
        lv_label_set_text_fmt(label, "%s%s", prefix, state_str);
    }
    else
    {
        lv_label_set_text(label, state_str);
    }

    lv_obj_set_style_text_color(
        label,
        lv_color_hex(get_state_color(health.state)),
        0
    );
}

static bool is_fresh(int64_t timestamp_ms, int64_t stale_timeout_ms)
{
    int64_t now_ms = esp_timer_get_time() / 1000;
    return (timestamp_ms > 0) && ((now_ms - timestamp_ms) <= stale_timeout_ms);
}

static const char *get_aqi_rating_text(uint8_t aqi)
{
    switch (aqi)
    {
        case 1: return "EXCELLENT";
        case 2: return "GOOD";
        case 3: return "MODERATE";
        case 4: return "POOR";
        case 5: return "UNHEALTHY";
        default: return "--";
    }
}

/* ========================================
 * NAVIGATION EVENTS
 * ======================================== */

static void ui_start_event(lv_event_t *event)
{
    (void)event;
    current_page = 0;
    ui_show_dashboard();
}

static void ui_home_event(lv_event_t *event)
{
    (void)event;
    ui_show_home();
}

static void ui_back_event(lv_event_t *event)
{
    (void)event;
    ui_show_dashboard();
}

static void ui_previous_event(lv_event_t *event)
{
    (void)event;
    if (current_page > 0)
    {
        current_page--;
        ui_render_dashboard();
    }
}

static void ui_next_event(lv_event_t *event)
{
    (void)event;
    if (current_page < PAGE_COUNT - 1)
    {
        current_page++;
        ui_render_dashboard();
    }
}

static void ui_bmp280_event(lv_event_t *e) { (void)e; ui_show_bmp280(); }
static void ui_dht11_event(lv_event_t *e)  { (void)e; ui_show_dht11(); }
static void ui_ens160_event(lv_event_t *e) { (void)e; ui_show_ens160(); }
static void ui_mq135_event(lv_event_t *e)  { (void)e; ui_show_mq135(); }
static void ui_mq4_event(lv_event_t *e)    { (void)e; ui_show_mq4(); }
static void ui_wifi_card_event(lv_event_t *e)
{
(void)e;
if (!bios_is_feature_enabled(BIOS_FEAT_WIFI)) {
    return;
}
ui_show_wifi();
}
static void ui_soil_event(lv_event_t *e)   { (void)e; ui_show_soil(); }
static void ui_ota_card_event(lv_event_t *e) { (void)e; ui_show_ota(); }

static void ui_gesture_event(lv_event_t *event)
{
    (void)event;
    if (current_screen != SCREEN_DASHBOARD)
    {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL)
    {
        return;
    }

    lv_dir_t direction = lv_indev_get_gesture_dir(indev);
    if (direction == LV_DIR_LEFT && current_page < PAGE_COUNT - 1)
    {
        current_page++;
        lv_indev_wait_release(indev);
        ui_render_dashboard();
    }
    else if (direction == LV_DIR_RIGHT && current_page > 0)
    {
        current_page--;
        lv_indev_wait_release(indev);
        ui_render_dashboard();
    }
}

/* ========================================
 * HOME SCREEN
 * ======================================== */

static void ui_bios_switch_event(lv_event_t *event)
{
    lv_obj_t *sw = lv_event_get_target(event);
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(event);
    bool is_on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    bios_set_feature_enabled((bios_feature_id_t)idx, is_on);
}

static bios_boot_target_t s_selected_boot_target = BIOS_BOOT_TARGET_OTA0;
static bios_category_t s_bios_active_tab = BIOS_CAT_SYSTEM;
static lv_obj_t *s_boot_target_label = NULL;
static lv_obj_t *s_bios_list = NULL;
static lv_obj_t *s_tab_sys_btn = NULL;
static lv_obj_t *s_tab_app_btn = NULL;

static void ui_bios_populate_list(void);

static void ui_bios_cycle_boot_target_event(lv_event_t *event)
{
    (void)event;
    for (int step = 1; step <= BIOS_BOOT_TARGET_COUNT; step++)
    {
        bios_boot_target_t candidate = (bios_boot_target_t)((s_selected_boot_target + step) % BIOS_BOOT_TARGET_COUNT);
        if (bios_is_boot_target_bootable(candidate))
        {
            s_selected_boot_target = candidate;
            if (s_boot_target_label != NULL)
            {
                lv_label_set_text(s_boot_target_label, bios_get_boot_target_name(s_selected_boot_target));
            }
            break;
        }
    }
}

static void ui_bios_tab_event(lv_event_t *event)
{
    bios_category_t target_tab = (bios_category_t)(uintptr_t)lv_event_get_user_data(event);
    if (s_bios_active_tab == target_tab)
    {
        return;
    }
    s_bios_active_tab = target_tab;

    if (s_tab_sys_btn != NULL && s_tab_app_btn != NULL)
    {
        lv_obj_set_style_bg_color(s_tab_sys_btn, lv_color_hex(s_bios_active_tab == BIOS_CAT_SYSTEM ? COLOR_TEMP : COLOR_CARD), 0);
        lv_obj_set_style_bg_color(s_tab_app_btn, lv_color_hex(s_bios_active_tab == BIOS_CAT_APP ? COLOR_TEAL : COLOR_CARD), 0);
    }
    ui_bios_populate_list();
}

static void ui_bios_save_reboot_event(lv_event_t *event)
{
    (void)event;
    bios_config_save();
    bios_apply_boot_target(s_selected_boot_target);
    vTaskDelay(pdMS_TO_TICKS(150));
    esp_restart();
}

typedef struct
{
    const char *component;
    const char *details;
    const char *status_text;
    uint32_t status_color;
} bios_hw_item_t;

static void ui_bios_get_module_status(module_id_t mod, bool fallback_ok, const char **out_text, uint32_t *out_color)
{
    module_health_t health = {0};
    if (health_monitor_get_health(mod, &health) == ESP_OK)
    {
        switch (health.state)
        {
            case MODULE_RUNNING:
                *out_text = "RUNNING";
                *out_color = COLOR_SOIL;
                return;
            case MODULE_INITIALIZING:
                *out_text = "INITIALIZING";
                *out_color = COLOR_TEMP;
                return;
            case MODULE_DEGRADED:
                *out_text = "DEGRADED";
                *out_color = COLOR_TEMP;
                return;
            case MODULE_OFFLINE:
                *out_text = "OFFLINE";
                *out_color = COLOR_ERROR;
                return;
            case MODULE_FAILED:
                *out_text = "FAILED";
                *out_color = COLOR_ERROR;
                return;
            case MODULE_NOT_INITIALIZED:
            default:
                *out_text = "NOT INIT";
                *out_color = COLOR_MUTED;
                return;
        }
    }
    *out_text = fallback_ok ? "READY" : "NOT INIT";
    *out_color = fallback_ok ? COLOR_TEAL : COLOR_MUTED;
}

static void ui_bios_add_section_header(lv_obj_t *parent, const char *text, uint32_t color)
{
    lv_obj_t *hdr = ui_create_label(parent, text, &lv_font_montserrat_14, color);
    lv_obj_set_width(hdr, 286);
}

static void ui_bios_add_hw_row(lv_obj_t *parent, const bios_hw_item_t *item)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, 286, 54);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x131E30), 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, lv_color_hex(0x23324A), 0);
    lv_obj_set_style_radius(row, 10, 0);
    lv_obj_set_style_pad_ver(row, 4, 0);
    lv_obj_set_style_pad_hor(row, 10, 0);

    lv_obj_t *name_lbl = ui_create_label(
        row, item->component, &lv_font_montserrat_14, COLOR_WHITE
    );
    lv_obj_set_width(name_lbl, 178);
    lv_label_set_long_mode(name_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_align(name_lbl, LV_ALIGN_TOP_LEFT, 0, 1);

    lv_obj_t *det_lbl = ui_create_label(
        row, item->details, &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_set_width(det_lbl, 178);
    lv_label_set_long_mode(det_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_align(det_lbl, LV_ALIGN_BOTTOM_LEFT, 0, -1);

    lv_obj_t *st_lbl = ui_create_label(
        row, item->status_text, &lv_font_montserrat_14, item->status_color
    );
    lv_obj_align(st_lbl, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void ui_bios_populate_hw_overview(lv_obj_t *parent)
{
    ui_bios_add_section_header(parent, "BIOS HARDWARE INITIALIZATION", COLOR_TEAL);

    const char *i2c_st = NULL, *spi_st = NULL, *disp_st = NULL, *touch_st = NULL, *adc_st = NULL;
    uint32_t i2c_col = COLOR_MUTED, spi_col = COLOR_MUTED, disp_col = COLOR_MUTED, touch_col = COLOR_MUTED, adc_col = COLOR_MUTED;

    ui_bios_get_module_status(MODULE_I2C, hal_i2c_is_initialized(), &i2c_st, &i2c_col);
    ui_bios_get_module_status(MODULE_SPI, hal_spi_is_initialized(), &spi_st, &spi_col);
    ui_bios_get_module_status(MODULE_DISPLAY, display_is_initialized(), &disp_st, &disp_col);
    ui_bios_get_module_status(MODULE_TOUCH, touch_is_initialized(), &touch_st, &touch_col);
    ui_bios_get_module_status(MODULE_ADC, hal_adc_is_initialized(), &adc_st, &adc_col);

    bool adc1_ok = hal_adc_is_unit1_initialized();
    bool adc2_ok = hal_adc_is_unit2_initialized();
    bool exp_ok  = bios_is_io_expander_detected();
    bool bl_ok   = display_is_backlight_initialized();
    bool btn_ok  = bios_is_boot_gpio_initialized();

    const bios_hw_item_t hw_items[] = {
        { "I2C Controller",   "I2C0 GPIO11 / GPIO10", i2c_st, i2c_col },
        { "SPI / QSPI Bus",   "SPI2 LCD 4-Lane DMA",  spi_st, spi_col },
        { "ADC1 Subsystem",   "GPIO1, GPIO3 (Calib)", adc1_ok ? adc_st : "FAILED", adc1_ok ? adc_col : COLOR_ERROR },
        { "ADC2 Subsystem",   "GPIO12 Soil (Calib)",  adc2_ok ? "RUNNING" : "OFFLINE", adc2_ok ? COLOR_SOIL : COLOR_ERROR },
        { "Display Driver",   "SPD2010 412x412 QSPI", disp_st, disp_col },
        { "Touch Controller", "SPD2010 I2C 0x53",     touch_st, touch_col },
        { "IO Expander",      "TCA9554 I2C 0x20",     exp_ok ? "READY" : "OFFLINE", exp_ok ? COLOR_SOIL : COLOR_TEMP },
        { "LCD Backlight",    "GPIO5 Output Control", bl_ok ? "RUNNING" : "FAILED", bl_ok ? COLOR_SOIL : COLOR_ERROR },
        { "BOOT Button GPIO", "GPIO0 Pull-Up Input",  btn_ok ? "READY" : "NOT INIT", btn_ok ? COLOR_SOIL : COLOR_MUTED }
    };

    for (size_t i = 0; i < (sizeof(hw_items) / sizeof(hw_items[0])); i++)
    {
        ui_bios_add_hw_row(parent, &hw_items[i]);
    }

    ui_bios_add_section_header(parent, "SYSTEM FEATURE GATES", COLOR_TEMP);
}
static void ui_bios_populate_list(void)
{
    if (s_bios_list == NULL)
    {
        return;
    }
    lv_obj_clean(s_bios_list);
    s_boot_target_label = NULL;

    /* On SYSTEM page, show Boot Partition Switcher at the top */
    if (s_bios_active_tab == BIOS_CAT_SYSTEM)
    {
        lv_obj_t *boot_row = lv_obj_create(s_bios_list);
        lv_obj_set_size(boot_row, 286, 62);
        lv_obj_set_scrollable(boot_row, false);
        lv_obj_set_style_bg_color(boot_row, lv_color_hex(0x1E293B), 0);
        lv_obj_set_style_border_width(boot_row, 1, 0);
        lv_obj_set_style_border_color(boot_row, lv_color_hex(COLOR_TEMP), 0);
        lv_obj_set_style_radius(boot_row, 10, 0);
        lv_obj_set_style_pad_ver(boot_row, 5, 0);
        lv_obj_set_style_pad_hor(boot_row, 12, 0);
        lv_obj_add_flag(boot_row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(boot_row, ui_bios_cycle_boot_target_event, LV_EVENT_CLICKED, NULL);

        lv_obj_t *boot_hdr = ui_create_label(
            boot_row, "NEXT BOOT PARTITION", &lv_font_montserrat_14, COLOR_MUTED
        );
        lv_obj_align(boot_hdr, LV_ALIGN_TOP_LEFT, 0, 1);

        s_boot_target_label = ui_create_label(
            boot_row, bios_get_boot_target_name(s_selected_boot_target), &lv_font_montserrat_16, COLOR_TEMP
        );
        lv_obj_align(s_boot_target_label, LV_ALIGN_BOTTOM_LEFT, 0, -1);

        lv_obj_t *swap_hint = ui_create_label(
            boot_row, "TAP", &lv_font_montserrat_14, COLOR_WHITE
        );
        lv_obj_align(swap_hint, LV_ALIGN_RIGHT_MID, 0, 0);
            ui_bios_populate_hw_overview(s_bios_list);
    }

    /* Populate matching category items (SYSTEM = inbuilt hardware, APP = external sensors) */
    size_t count = bios_get_feature_count();
    for (size_t i = 0; i < count; i++)
    {
        const bios_feature_t *feat = bios_get_feature_by_index(i);
        if (feat == NULL || feat->category != s_bios_active_tab)
        {
            continue;
        }

        lv_obj_t *row = lv_obj_create(s_bios_list);
        lv_obj_set_size(row, 286, 62);
        lv_obj_set_scrollable(row, false);
        lv_obj_set_style_bg_color(row, lv_color_hex(COLOR_CARD), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_pad_ver(row, 5, 0);
        lv_obj_set_style_pad_hor(row, 12, 0);

        lv_obj_t *name_lbl = ui_create_label(
            row, feat->name, &lv_font_montserrat_16, COLOR_WHITE
        );
        lv_obj_set_width(name_lbl, 200);
        lv_label_set_long_mode(name_lbl, LV_LABEL_LONG_CLIP);
        lv_obj_align(name_lbl, LV_ALIGN_TOP_LEFT, 0, 1);

        lv_obj_t *bus_lbl = ui_create_label(
            row, feat->hw_bus, &lv_font_montserrat_14,
            s_bios_active_tab == BIOS_CAT_SYSTEM ? COLOR_TEMP : COLOR_TEAL
        );
        lv_obj_set_width(bus_lbl, 200);
        lv_label_set_long_mode(bus_lbl, LV_LABEL_LONG_CLIP);
        lv_obj_align(bus_lbl, LV_ALIGN_BOTTOM_LEFT, 0, -1);

        lv_obj_t *sw = lv_switch_create(row);
        lv_obj_set_size(sw, 50, 28);
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
        if (feat->enabled)
        {
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(
            sw, ui_bios_switch_event, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)i
        );
    }
}

void ui_show_bios(void)
{
    bios_set_ui_active(true);
    current_screen = SCREEN_BIOS;
    lv_obj_t *screen = ui_prepare_screen();
    s_bios_active_tab = BIOS_CAT_SYSTEM;

    s_selected_boot_target = bios_get_boot_target();
    if (!bios_is_boot_target_bootable(s_selected_boot_target))
    {
        s_selected_boot_target = BIOS_BOOT_TARGET_BIOS;
    }

    lv_obj_t *title = ui_create_label(
        screen, "BIOS SETUP", &lv_font_montserrat_20, COLOR_TEMP
    );
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -166);

    lv_obj_t *sub = ui_create_label(
        screen, "", &lv_font_montserrat_14, COLOR_TEAL
    );
    lv_label_set_text_fmt(sub, "SLOT: %s", bios_get_running_partition_label());
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, -145);

    /* Two-Page Tab Selector: SYSTEM (Inbuilt Hardware) | APP (External Sensors) */
    s_tab_sys_btn = lv_button_create(screen);
    lv_obj_set_size(s_tab_sys_btn, 128, 30);
    lv_obj_align(s_tab_sys_btn, LV_ALIGN_CENTER, -68, -118);
    lv_obj_set_style_radius(s_tab_sys_btn, 8, 0);
    lv_obj_set_style_bg_color(s_tab_sys_btn, lv_color_hex(COLOR_TEMP), 0);
    lv_obj_add_event_cb(s_tab_sys_btn, ui_bios_tab_event, LV_EVENT_CLICKED, (void *)(uintptr_t)BIOS_CAT_SYSTEM);
    lv_obj_t *sys_lbl = ui_create_label(s_tab_sys_btn, "SYSTEM", &lv_font_montserrat_14, COLOR_WHITE);
    lv_obj_center(sys_lbl);

    s_tab_app_btn = lv_button_create(screen);
    lv_obj_set_size(s_tab_app_btn, 128, 30);
    lv_obj_align(s_tab_app_btn, LV_ALIGN_CENTER, 68, -118);
    lv_obj_set_style_radius(s_tab_app_btn, 8, 0);
    lv_obj_set_style_bg_color(s_tab_app_btn, lv_color_hex(COLOR_CARD), 0);
    lv_obj_add_event_cb(s_tab_app_btn, ui_bios_tab_event, LV_EVENT_CLICKED, (void *)(uintptr_t)BIOS_CAT_APP);
    lv_obj_t *app_lbl = ui_create_label(s_tab_app_btn, "APP", &lv_font_montserrat_14, COLOR_WHITE);
    lv_obj_center(app_lbl);

    /* Scrollable List Container */
    s_bios_list = lv_obj_create(screen);
    lv_obj_set_size(s_bios_list, 316, 198);
    lv_obj_align(s_bios_list, LV_ALIGN_CENTER, 0, 2);
    lv_obj_set_style_bg_color(s_bios_list, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_border_width(s_bios_list, 1, 0);
    lv_obj_set_style_border_color(s_bios_list, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_radius(s_bios_list, 14, 0);
    lv_obj_set_style_pad_all(s_bios_list, 8, 0);
    lv_obj_set_flex_flow(s_bios_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_bios_list, 8, 0);

    ui_bios_populate_list();

    lv_obj_t *save_btn = ui_create_button(
        screen, "SAVE & REBOOT", 190, 42, ui_bios_save_reboot_event
    );
    lv_obj_set_style_bg_color(save_btn, lv_color_hex(0xD97706), 0);
    lv_obj_align(save_btn, LV_ALIGN_CENTER, 0, 138);
}
/* ========================================
 * WI-FI SETTINGS & SCANNER SCREEN (OS)
 * ======================================== */


static lv_obj_t *s_wifi_status_lbl = NULL;
static lv_obj_t *s_wifi_ip_lbl = NULL;
static lv_obj_t *s_wifi_list = NULL;
static lv_obj_t *s_wifi_pwd_modal = NULL;
static lv_obj_t *s_wifi_pwd_ta = NULL;
static char s_selected_ssid[WIFI_SERVICE_SSID_SIZE] = {0};
static bool s_wifi_list_populated = false;

static void ui_wifi_open_event(lv_event_t *event)
{
    (void)event;
    if (!bios_is_feature_enabled(BIOS_FEAT_WIFI)) {
        return;
    }
    ui_show_wifi();
}

static void ui_wifi_back_event(lv_event_t *event)
{
    (void)event;
    ui_show_dashboard();
}

static void ui_wifi_scan_event(lv_event_t *event)
{
    (void)event;
    s_wifi_list_populated = false;
    if (s_wifi_list != NULL) {
        lv_obj_clean(s_wifi_list);
        lv_obj_t *msg = ui_create_label(s_wifi_list, "Scanning networks...", &lv_font_montserrat_14, COLOR_TEAL);
        lv_obj_center(msg);
    }
    wifi_service_start_scan();
}

static void ui_wifi_forget_event(lv_event_t *event)
{
    (void)event;
    wifi_service_forget_network();
}

static void ui_wifi_pwd_cancel_event(lv_event_t *event)
{
    (void)event;
    if (s_wifi_pwd_modal != NULL) {
        lv_obj_delete(s_wifi_pwd_modal);
        s_wifi_pwd_modal = NULL;
        s_wifi_pwd_ta = NULL;
    }
}

static void ui_wifi_kb_event(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_READY) {
        const char *pwd = (s_wifi_pwd_ta != NULL) ? lv_textarea_get_text(s_wifi_pwd_ta) : "";
        wifi_service_connect(s_selected_ssid, pwd, true);
        ui_wifi_pwd_cancel_event(NULL);
    } else if (code == LV_EVENT_CANCEL) {
        ui_wifi_pwd_cancel_event(NULL);
    }
}

static void ui_wifi_open_password_modal(const char *ssid)
{
    if (s_wifi_pwd_modal != NULL) {
        lv_obj_delete(s_wifi_pwd_modal);
        s_wifi_pwd_modal = NULL;
    }

    lv_obj_t *screen = lv_screen_active();
    s_wifi_pwd_modal = lv_obj_create(screen);
    lv_obj_set_size(s_wifi_pwd_modal, 390, 340);
    lv_obj_align(s_wifi_pwd_modal, LV_ALIGN_CENTER, 0, 12);
    lv_obj_set_style_bg_color(s_wifi_pwd_modal, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_border_color(s_wifi_pwd_modal, lv_color_hex(COLOR_TEAL), 0);
    lv_obj_set_style_border_width(s_wifi_pwd_modal, 2, 0);
    lv_obj_set_style_radius(s_wifi_pwd_modal, 16, 0);
    lv_obj_set_style_pad_all(s_wifi_pwd_modal, 8, 0);
    lv_obj_set_scrollable(s_wifi_pwd_modal, false);

    lv_obj_t *hdr = ui_create_label(s_wifi_pwd_modal, ssid, &lv_font_montserrat_16, COLOR_TEAL);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 4);

    s_wifi_pwd_ta = lv_textarea_create(s_wifi_pwd_modal);
    lv_obj_set_size(s_wifi_pwd_ta, 260, 40);
    lv_obj_align(s_wifi_pwd_ta, LV_ALIGN_TOP_LEFT, 8, 30);
    lv_textarea_set_one_line(s_wifi_pwd_ta, true);
    lv_textarea_set_password_mode(s_wifi_pwd_ta, false);
    lv_textarea_set_placeholder_text(s_wifi_pwd_ta, "Enter Wi-Fi Password");

    lv_obj_t *cancel_btn = ui_create_button(s_wifi_pwd_modal, "X", 44, 40, ui_wifi_pwd_cancel_event);
    lv_obj_set_style_bg_color(cancel_btn, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_align(cancel_btn, LV_ALIGN_TOP_RIGHT, -8, 30);

    lv_obj_t *kb = lv_keyboard_create(s_wifi_pwd_modal);
    lv_obj_set_size(kb, 368, 225);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, s_wifi_pwd_ta);
    lv_obj_add_event_cb(kb, ui_wifi_kb_event, LV_EVENT_ALL, NULL);
}

static void ui_wifi_network_click_event(lv_event_t *event)
{
    lv_obj_t *btn = lv_event_get_target(event);
    const char *ssid = (const char *)lv_event_get_user_data(event);
    bool secured = lv_obj_has_state(btn, LV_STATE_USER_1);

    if (ssid == NULL || ssid[0] == '\0') {
        return;
    }

    snprintf(s_selected_ssid, sizeof(s_selected_ssid), "%s", ssid);
    if (!secured) {
        wifi_service_connect(s_selected_ssid, "", true);
    } else {
        ui_wifi_open_password_modal(s_selected_ssid);
    }
}

static void ui_wifi_populate_scan_list(void)
{
    if (s_wifi_list == NULL) {
        return;
    }

    wifi_service_network_t nets[WIFI_SERVICE_MAX_NETWORKS] = {0};
    size_t count = 0;
    if (wifi_service_get_scan_results(nets, WIFI_SERVICE_MAX_NETWORKS, &count) != ESP_OK) {
        return;
    }

    lv_obj_clean(s_wifi_list);
    if (count == 0) {
        lv_obj_t *empty = ui_create_label(s_wifi_list, "No networks found", &lv_font_montserrat_14, COLOR_MUTED);
        lv_obj_center(empty);
        s_wifi_list_populated = true;
        return;
    }

    static char s_ssid_pool[WIFI_SERVICE_MAX_NETWORKS][WIFI_SERVICE_SSID_SIZE];
    for (size_t i = 0; i < count; i++) {
        snprintf(s_ssid_pool[i], sizeof(s_ssid_pool[i]), "%s", nets[i].ssid);

        lv_obj_t *row = lv_button_create(s_wifi_list);
        lv_obj_set_size(row, 268, 42);
        lv_obj_set_style_bg_color(row, lv_color_hex(COLOR_CARD), 0);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_pad_hor(row, 10, 0);
        if (nets[i].password_required) {
            lv_obj_add_state(row, LV_STATE_USER_1);
        }
        lv_obj_add_event_cb(row, ui_wifi_network_click_event, LV_EVENT_CLICKED, s_ssid_pool[i]);

        lv_obj_t *ssid_lbl = ui_create_label(row, s_ssid_pool[i], &lv_font_montserrat_14, COLOR_WHITE);
        lv_obj_set_width(ssid_lbl, 175);
        lv_label_set_long_mode(ssid_lbl, LV_LABEL_LONG_CLIP);
        lv_obj_align(ssid_lbl, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t *rssi_lbl = ui_create_label(row, "", &lv_font_montserrat_14, COLOR_TEAL);
        lv_label_set_text_fmt(rssi_lbl, "%ddBm%s", nets[i].rssi, nets[i].password_required ? "*" : "");
        lv_obj_align(rssi_lbl, LV_ALIGN_RIGHT_MID, 0, 0);
    }

    s_wifi_list_populated = true;
}

static lv_obj_t *s_settings_wifi_lbl = NULL;

static void ui_settings_back_event(lv_event_t *event)
{
    (void)event;
    ui_show_dashboard();
}

void ui_show_settings(void)
{
    bios_set_ui_active(false);
    current_screen = SCREEN_SETTINGS;
    lv_obj_t *screen = ui_prepare_screen();
    s_settings_wifi_lbl = NULL;

    lv_obj_t *title = ui_create_label(screen, "SETTINGS", &lv_font_montserrat_24, COLOR_TEAL);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -142);

    lv_obj_t *sub = ui_create_label(screen, "SYSTEM & CONNECTIVITY", &lv_font_montserrat_14, COLOR_MUTED);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, -114);

    bool wifi_bios_on = bios_is_feature_enabled(BIOS_FEAT_WIFI);
    lv_obj_t *wifi_btn = ui_create_button(
        screen,
        wifi_bios_on ? "WI-FI: READY" : "WI-FI: OFF IN BIOS",
        240,
        54,
        ui_wifi_open_event
    );
    lv_obj_set_style_bg_color(
        wifi_btn,
        lv_color_hex(wifi_bios_on ? 0x1E293B : 0x111827),
        0
    );
    if (!wifi_bios_on) {
        lv_obj_add_state(wifi_btn, LV_STATE_DISABLED);
    }
    s_settings_wifi_lbl = lv_obj_get_child(wifi_btn, 0);
    lv_obj_align(wifi_btn, LV_ALIGN_CENTER, 0, -36);

    lv_obj_t *bios_hint = ui_create_label(
        screen,
        wifi_bios_on ? "Tap WI-FI to scan & connect" : "Enable Wi-Fi Radio in BIOS Setup",
        &lv_font_montserrat_14,
        wifi_bios_on ? COLOR_SOIL : COLOR_ERROR
    );
    lv_obj_align(bios_hint, LV_ALIGN_CENTER, 0, 12);

    lv_obj_t *back_btn = ui_create_button(screen, "BACK TO MENU", 190, 46, ui_settings_back_event);
    lv_obj_align(back_btn, LV_ALIGN_CENTER, 0, 108);

    ui_update();
}

void ui_show_wifi(void)
{
    bios_set_ui_active(false);
    current_screen = SCREEN_WIFI;
    lv_obj_t *screen = ui_prepare_screen();

    s_wifi_pwd_modal = NULL;
    s_wifi_pwd_ta = NULL;
    s_wifi_list_populated = false;

    lv_obj_t *title = ui_create_label(screen, "WI-FI SETUP", &lv_font_montserrat_20, COLOR_TEAL);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -162);

    s_wifi_status_lbl = ui_create_label(screen, "State: Checking...", &lv_font_montserrat_14, COLOR_WHITE);
    lv_obj_align(s_wifi_status_lbl, LV_ALIGN_CENTER, 0, -136);

    s_wifi_ip_lbl = ui_create_label(screen, "IP: --", &lv_font_montserrat_14, COLOR_SOIL);
    lv_obj_align(s_wifi_ip_lbl, LV_ALIGN_CENTER, 0, -116);

    s_wifi_list = lv_obj_create(screen);
    lv_obj_set_size(s_wifi_list, 296, 178);
    lv_obj_align(s_wifi_list, LV_ALIGN_CENTER, 0, -8);
    lv_obj_set_style_bg_color(s_wifi_list, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_border_color(s_wifi_list, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_border_width(s_wifi_list, 1, 0);
    lv_obj_set_style_radius(s_wifi_list, 14, 0);
    lv_obj_set_style_pad_all(s_wifi_list, 6, 0);
    lv_obj_set_flex_flow(s_wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_wifi_list, 6, 0);

    lv_obj_t *hint = ui_create_label(s_wifi_list, "Tap SCAN to search networks", &lv_font_montserrat_14, COLOR_MUTED);
    lv_obj_center(hint);

    lv_obj_t *scan_btn = ui_create_button(screen, "SCAN", 90, 42, ui_wifi_scan_event);
    lv_obj_set_style_bg_color(scan_btn, lv_color_hex(0x0D9488), 0);
    lv_obj_align(scan_btn, LV_ALIGN_CENTER, -96, 114);

    lv_obj_t *forget_btn = ui_create_button(screen, "FORGET", 96, 42, ui_wifi_forget_event);
    lv_obj_set_style_bg_color(forget_btn, lv_color_hex(0xB91C1C), 0);
    lv_obj_align(forget_btn, LV_ALIGN_CENTER, 4, 114);

    lv_obj_t *back_btn = ui_create_button(screen, "BACK", 84, 42, ui_wifi_back_event);
    lv_obj_align(back_btn, LV_ALIGN_CENTER, 100, 114);

    wifi_service_start_scan();
    ui_update();
}
void ui_show_home(void)
{
    bios_set_ui_active(false);
    current_screen = SCREEN_HOME;
    lv_obj_t *screen = ui_prepare_screen();

    lv_obj_t *title = ui_create_label(
        screen, "E-NOSE", &lv_font_montserrat_40, COLOR_TEAL
    );
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -112);

    lv_obj_t *subtitle = ui_create_label(
        screen, "ENVIRONMENTAL\nMONITORING SYSTEM", &lv_font_montserrat_16, COLOR_MUTED
    );
    lv_obj_set_style_text_align(subtitle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(subtitle, LV_ALIGN_CENTER, 0, -50);

    lv_obj_t *status = ui_create_label(
        screen, "SYSTEM READY", &lv_font_montserrat_20, COLOR_SOIL
    );
    lv_obj_align(status, LV_ALIGN_CENTER, 0, 10);

    lv_obj_t *start = ui_create_button(
        screen, "START", 190, 60, ui_start_event
    );
        lv_obj_align(start, LV_ALIGN_CENTER, 0, 83);

    char home_ver[40];
    snprintf(home_ver, sizeof(home_ver), "v%s", esp_app_get_description()->version);
    lv_obj_t *version = ui_create_label(
        screen, home_ver, &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_align(version, LV_ALIGN_CENTER, 0, 150);
}

/* ========================================
 * SENSOR CARD & DETAIL SCREEN BUILDERS
 * ======================================== */

static lv_obj_t *ui_create_sensor_card(
    lv_obj_t *parent,
    const char *name,
    const char *value1,
    const char *value2,
    uint32_t color,
    int y,
    lv_event_cb_t callback,
    sensor_card_refs_t *out_refs)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, 300, 100);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_scrollable(card, false);
    lv_obj_set_style_bg_color(card, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 18, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(color), 0);
    lv_obj_set_style_pad_all(card, 10, 0);

    lv_obj_t *title = ui_create_label(
        card, name, &lv_font_montserrat_20, color
    );
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 2, 0);

    lv_obj_t *status = ui_create_label(
        card, "OFFLINE", &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_align(status, LV_ALIGN_TOP_RIGHT, 0, 3);

    lv_obj_t *reading1 = ui_create_label(
        card, value1, &lv_font_montserrat_16, COLOR_WHITE
    );
    lv_obj_align(reading1, LV_ALIGN_TOP_LEFT, 2, 33);

    lv_obj_t *reading2 = ui_create_label(
        card, value2, &lv_font_montserrat_16, COLOR_WHITE
    );
    lv_obj_align(reading2, LV_ALIGN_TOP_LEFT, 2, 56);

    if (out_refs != NULL)
    {
        out_refs->status = status;
        out_refs->line1 = reading1;
        out_refs->line2 = reading2;
    }

    if (callback != NULL)
    {
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, callback, LV_EVENT_CLICKED, NULL);
    }

    return card;
}

static void ui_build_detail_layout(
    const char *sensor_title,
    uint32_t title_color,
    const char *metric1_heading,
    uint32_t metric1_color,
    const char *metric2_heading,
    uint32_t metric2_color,
    bool has_tertiary)
{
    lv_obj_t *screen = ui_prepare_screen();

    lv_obj_t *title = ui_create_label(
        screen, sensor_title, &lv_font_montserrat_32, title_color
    );
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -142);

    lv_obj_t *h1 = ui_create_label(
        screen, metric1_heading, &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_align(h1, LV_ALIGN_CENTER, 0, -96);

    detail_primary_val = ui_create_label(
        screen, "--", &lv_font_montserrat_32, metric1_color
    );
    lv_obj_align(detail_primary_val, LV_ALIGN_CENTER, 0, -64);

    lv_obj_t *h2 = ui_create_label(
        screen, metric2_heading, &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_align(h2, LV_ALIGN_CENTER, 0, -14);

    detail_secondary_val = ui_create_label(
        screen, "--", &lv_font_montserrat_24, metric2_color
    );
    lv_obj_align(detail_secondary_val, LV_ALIGN_CENTER, 0, 18);

    if (has_tertiary)
    {
        detail_tertiary_val = ui_create_label(
            screen, "--", &lv_font_montserrat_16, COLOR_WHITE
        );
        lv_obj_align(detail_tertiary_val, LV_ALIGN_CENTER, 0, 62);
    }

    detail_status_label = ui_create_label(
        screen, "Status: OFFLINE", &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_align(detail_status_label, LV_ALIGN_CENTER, 0, 102);

    lv_obj_t *back = ui_create_button(screen, "BACK", 120, 42, ui_back_event);
    lv_obj_align(back, LV_ALIGN_CENTER, 0, 151);
}

/* ========================================
 * DASHBOARD NAVIGATION & PAGES
 * ======================================== */

static void ui_open_settings_event(lv_event_t *event)
{
    (void)event;
    ui_show_settings();
}

static void ui_create_navigation(lv_obj_t *screen)
{

    lv_obj_t *previous = ui_create_button(screen, "<", 48, 38, ui_previous_event);
    lv_obj_align(previous, LV_ALIGN_CENTER, -100, 125);

    lv_obj_t *next = ui_create_button(screen, ">", 48, 38, ui_next_event);
    lv_obj_align(next, LV_ALIGN_CENTER, 100, 125);

    if (current_page == 0)
    {
        lv_obj_add_state(previous, LV_STATE_DISABLED);
    }
    if (current_page == PAGE_COUNT - 1)
    {
        lv_obj_add_state(next, LV_STATE_DISABLED);
    }

    for (int i = 0; i < PAGE_COUNT; i++)
    {
        lv_obj_t *dot = lv_obj_create(screen);
        lv_obj_set_size(dot, 10, 10);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        lv_obj_set_style_bg_color(
            dot,
            lv_color_hex(i == current_page ? COLOR_TEAL : COLOR_MUTED),
            0
        );
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(dot, LV_ALIGN_CENTER, (i * 20) - ((PAGE_COUNT - 1) * 10), 125);
    }

    lv_obj_t *home = ui_create_button(screen, "HOME", 100, 34, ui_home_event);
    lv_obj_align(home, LV_ALIGN_CENTER, 0, 168);
}

static void ui_ota_mode_toggle_event(lv_event_t *e)
{
    (void)e;
    s_ota_module_mode = !s_ota_module_mode;
    if (s_ota_mode_lbl != NULL)
    {
        lv_label_set_text(s_ota_mode_lbl, s_ota_module_mode ? "MODE: MODULES" : "MODE: FIRMWARE");
    }
    ui_update();
}

static void ui_ota_check_event(lv_event_t *e)
{
    (void)e;
    esp_err_t err = s_ota_module_mode ? module_ota_check_manifest() : ota_service_check_for_update();
    if (err != ESP_OK && s_ota_state_lbl != NULL)
    {
        lv_label_set_text_fmt(s_ota_state_lbl, "Check failed: %s", esp_err_to_name(err));
        lv_obj_set_style_text_color(s_ota_state_lbl, lv_color_hex(COLOR_ERROR), 0);
    }
    ui_update();
}

static void ui_ota_install_event(lv_event_t *e)
{
    (void)e;
    esp_err_t err = s_ota_module_mode ? module_ota_install_available() : ota_service_install_update();
    if (err != ESP_OK && s_ota_state_lbl != NULL)
    {
        lv_label_set_text_fmt(s_ota_state_lbl, "Install failed: %s", esp_err_to_name(err));
        lv_obj_set_style_text_color(s_ota_state_lbl, lv_color_hex(COLOR_ERROR), 0);
    }
    ui_update();
}

void ui_show_ota(void)
{
    current_screen = SCREEN_OTA;
    lv_obj_t *screen = ui_prepare_screen();

    lv_obj_t *title = ui_create_label(
        screen, "FIRMWARE UPDATE", &lv_font_montserrat_20, COLOR_TEAL
    );
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -152);

    const esp_partition_t *running = esp_ota_get_running_partition();
    char ver[OTA_VERSION_MAX_SIZE] = "1.0.0";
    (void)ota_service_get_current_version(ver, sizeof(ver));

    s_ota_slot_lbl = ui_create_label(
        screen, "", &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_label_set_text_fmt(
        s_ota_slot_lbl,
        "Slot: %s | v%s",
        (running != NULL) ? running->label : "unknown",
        ver
    );
    lv_obj_align(s_ota_slot_lbl, LV_ALIGN_CENTER, 0, -128);

    s_ota_mode_btn = ui_create_button(screen, s_ota_module_mode ? "MODE: MODULES" : "MODE: FIRMWARE", 156, 26, ui_ota_mode_toggle_event);
    lv_obj_set_style_bg_color(s_ota_mode_btn, lv_color_hex(COLOR_CARD), 0);
    s_ota_mode_lbl = lv_obj_get_child(s_ota_mode_btn, 0);
    if (s_ota_mode_lbl != NULL)
    {
        lv_obj_set_style_text_font(s_ota_mode_lbl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(s_ota_mode_lbl, lv_color_hex(COLOR_TEAL), 0);
    }
    lv_obj_align(s_ota_mode_btn, LV_ALIGN_CENTER, 0, -102);

    /* Status & Release Notes Card */
    lv_obj_t *card = lv_obj_create(screen);
    lv_obj_set_size(card, 296, 108);
    lv_obj_set_style_bg_color(card, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x26364F), 0);
    lv_obj_set_style_pad_all(card, 10, 0);
    lv_obj_set_scrollable(card, false);
    lv_obj_set_size(card, 296, 98);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -36);

    s_ota_state_lbl = ui_create_label(
        card, "Tap CHECK to scan GitHub", &lv_font_montserrat_16, COLOR_WHITE
    );
    lv_label_set_long_mode(s_ota_state_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_ota_state_lbl, 272);
    lv_obj_align(s_ota_state_lbl, LV_ALIGN_TOP_LEFT, 0, 0);

    s_ota_notes_lbl = ui_create_label(
        card, "Requires active Wi-Fi connection", &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_label_set_long_mode(s_ota_notes_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_ota_notes_lbl, 272);
    lv_obj_align(s_ota_notes_lbl, LV_ALIGN_TOP_LEFT, 0, 28);

    /* Download / Verification Progress Bar */
    s_ota_progress_bar = lv_bar_create(screen);
    lv_obj_set_size(s_ota_progress_bar, 268, 12);
    lv_bar_set_range(s_ota_progress_bar, 0, 100);
    lv_bar_set_value(s_ota_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_ota_progress_bar, lv_color_hex(COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ota_progress_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ota_progress_bar, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ota_progress_bar, lv_color_hex(COLOR_TEAL), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ota_progress_bar, 6, LV_PART_INDICATOR);
    lv_obj_align(s_ota_progress_bar, LV_ALIGN_CENTER, 0, 28);

    s_ota_progress_lbl = ui_create_label(
        screen, "Progress: 0%", &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_obj_align(s_ota_progress_lbl, LV_ALIGN_CENTER, 0, 50);

    /* Action Buttons */
    s_ota_check_btn = ui_create_button(screen, "CHECK", 132, 40, ui_ota_check_event);
    lv_obj_align(s_ota_check_btn, LV_ALIGN_CENTER, -74, 96);

    s_ota_install_btn = ui_create_button(screen, "INSTALL", 132, 40, ui_ota_install_event);
    lv_obj_set_style_bg_color(s_ota_install_btn, lv_color_hex(0x16A34A), 0);
    lv_obj_add_state(s_ota_install_btn, LV_STATE_DISABLED);
    lv_obj_align(s_ota_install_btn, LV_ALIGN_CENTER, 74, 96);

    s_ota_back_btn = ui_create_button(screen, "BACK", 120, 38, ui_back_event);
    lv_obj_align(s_ota_back_btn, LV_ALIGN_CENTER, 0, 152);

    ui_update();
}

static void ui_render_dashboard(void)
{
    current_screen = SCREEN_DASHBOARD;
    lv_obj_t *screen = ui_prepare_screen();

    lv_obj_t *title = ui_create_label(
        screen, "SENSOR MONITOR", &lv_font_montserrat_20, COLOR_TEAL
    );
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -151);

    lv_obj_t *page = ui_create_label(
        screen, "", &lv_font_montserrat_14, COLOR_MUTED
    );
    lv_label_set_text_fmt(page, "Page %d / %d", current_page + 1, PAGE_COUNT);
    lv_obj_align(page, LV_ALIGN_CENTER, 0, -124);

    switch (current_page)
    {
        case 0:
            ui_create_sensor_card(
                screen, "BMP280", "Temperature: -- C", "Pressure: -- hPa",
                COLOR_PRESSURE, -55, ui_bmp280_event, &card_top
            );
            ui_create_sensor_card(
                screen, "DHT11", "Temperature: -- C", "Humidity: -- %",
                COLOR_HUMIDITY, 55, ui_dht11_event, &card_bottom
            );
            break;

        case 1:
            ui_create_sensor_card(
                screen, "ENS160", "AQI: -- | eCO2: -- ppm", "TVOC: -- ppb",
                COLOR_AIR, -55, ui_ens160_event, &card_top
            );
            ui_create_sensor_card(
                screen, "MQ135", "Sensor: -- mV (ADC --)", "Heater: Waiting",
                COLOR_AIR, 55, ui_mq135_event, &card_bottom
            );
            break;

        case 2:
            ui_create_sensor_card(
                screen, "MQ4", "Sensor: -- mV (ADC --)", "Heater: Waiting",
                COLOR_TEMP, -55, ui_mq4_event, &card_top
            );
            ui_create_sensor_card(
                screen, "Soil Moisture", "Moisture: -- %", "Voltage: -- mV",
                COLOR_SOIL, 55, ui_soil_event, &card_bottom
            );
            break;

                case 3:
        {
            bool wifi_on = bios_is_feature_enabled(BIOS_FEAT_WIFI);
            const esp_partition_t *running = esp_ota_get_running_partition();
            char ver[OTA_VERSION_MAX_SIZE] = "1.0.0";
            char line1[64] = {0};
            (void)ota_service_get_current_version(ver, sizeof(ver));
            snprintf(line1, sizeof(line1), "v%s | Slot: %s",
                     ver, (running != NULL) ? running->label : "bios");

            ui_create_sensor_card(
                screen,
                "WI-FI",
                wifi_on ? "Radio: Enabled" : "Radio: Disabled in BIOS",
                wifi_on ? "Tap to scan & connect" : "Enable in BIOS Setup",
                wifi_on ? COLOR_TEAL : COLOR_MUTED,
                -55,
                wifi_on ? ui_wifi_card_event : NULL,
                &card_top
            );
            ui_create_sensor_card(
                screen,
                "FIRMWARE OTA",
                line1,
                "Tap to check for updates",
                COLOR_PRESSURE,
                55,
                ui_ota_card_event,
                &card_bottom
            );
            break;
        }

        default:
            current_page = 0;
            break;
    }

    ui_create_navigation(screen);
    ui_update();
}

void ui_show_dashboard(void)
{
    ui_render_dashboard();
}

/* ========================================
 * INDIVIDUAL SENSOR DETAIL SCREENS (ALL 6)
 * ======================================== */

void ui_show_bmp280(void)
{
    current_screen = SCREEN_BMP280;
    ui_build_detail_layout(
        "BMP280", COLOR_TEAL,
        "TEMPERATURE", COLOR_TEMP,
        "ATMOSPHERIC PRESSURE", COLOR_PRESSURE,
        false
    );

    lv_obj_t *sub = ui_create_label(
        lv_screen_active(),
        "BMP280 ENVIRONMENTAL DATA",
        &lv_font_montserrat_14,
        COLOR_MUTED
    );
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, -118);

    ui_update();
}

void ui_show_dht11(void)
{
    current_screen = SCREEN_DHT11;
    ui_build_detail_layout(
        "DHT11", COLOR_HUMIDITY,
        "TEMPERATURE", COLOR_TEMP,
        "RELATIVE HUMIDITY", COLOR_HUMIDITY,
        false
    );
    ui_update();
}

static void ui_ens160_set_page(uint8_t page)
{
s_ens_page = (page > 1) ? 1 : page;

if (s_ens_page_overview != NULL)
{
    if (s_ens_page == 0)
        lv_obj_remove_flag(s_ens_page_overview, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(s_ens_page_overview, LV_OBJ_FLAG_HIDDEN);
}

if (s_ens_page_diag != NULL)
{
    if (s_ens_page == 1)
        lv_obj_remove_flag(s_ens_page_diag, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(s_ens_page_diag, LV_OBJ_FLAG_HIDDEN);
}

if (s_ens_page_btn != NULL)
{
    lv_obj_t *btn_lbl = lv_obj_get_child(s_ens_page_btn, 0);
    if (btn_lbl != NULL)
    {
        lv_label_set_text(btn_lbl, (s_ens_page == 0) ? "DIAGNOSTICS" : "OVERVIEW");
    }
}

ui_update();
}

static void ui_ens160_toggle_page_event(lv_event_t *e)
{
(void)e;
ui_ens160_set_page((s_ens_page == 0) ? 1 : 0);
}

static const char *ens160_aqi_category_name(uint8_t aqi)
{
switch (aqi)
{
    case 1: return "EXCELLENT";
    case 2: return "GOOD";
    case 3: return "MODERATE";
    case 4: return "POOR";
    case 5: return "UNHEALTHY";
    default: return "UNAVAILABLE";
}
}

static uint32_t ens160_aqi_category_color(uint8_t aqi)
{
switch (aqi)
{
    case 1: return COLOR_SOIL;
    case 2: return COLOR_AIR;
    case 3: return COLOR_TEMP;
    case 4:
    case 5: return COLOR_ERROR;
    default: return COLOR_MUTED;
}
}

static lv_obj_t *ui_ens_make_metric_card(lv_obj_t *parent, const char *title,
                                     const char *init_val, uint32_t accent_hex,
                                     int32_t x_ofs, lv_obj_t **out_val_lbl)
{
lv_obj_t *card = lv_obj_create(parent);
lv_obj_set_size(card, 146, 62);
lv_obj_align(card, LV_ALIGN_TOP_MID, x_ofs, 92);
lv_obj_set_style_bg_color(card, lv_color_hex(COLOR_CARD), 0);
lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
lv_obj_set_style_border_color(card, lv_color_hex(accent_hex), 0);
lv_obj_set_style_border_width(card, 1, 0);
lv_obj_set_style_radius(card, 10, 0);
lv_obj_set_style_pad_all(card, 6, 0);
lv_obj_set_scrollable(card, false);

lv_obj_t *hdr = ui_create_label(card, title, &lv_font_montserrat_14, accent_hex);
lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 0);

lv_obj_t *val = ui_create_label(card, init_val, &lv_font_montserrat_16, COLOR_WHITE);
lv_obj_align(val, LV_ALIGN_BOTTOM_MID, 0, -2);
*out_val_lbl = val;
return card;
}

void ui_show_ens160(void)
{
current_screen = SCREEN_ENS160;
s_ens_page = 0;

lv_obj_t *screen = ui_prepare_screen();
detail_primary_val = NULL;
detail_secondary_val = NULL;
detail_tertiary_val = NULL;
detail_status_label = NULL;

/* Circular-safe header */
lv_obj_t *title = ui_create_label(screen, "ENS160", &lv_font_montserrat_20, COLOR_AIR);
lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 22);

/* Page 1: Air Quality Overview */
s_ens_page_overview = lv_obj_create(screen);
lv_obj_set_size(s_ens_page_overview, 336, 228);
lv_obj_align(s_ens_page_overview, LV_ALIGN_CENTER, 0, -14);
lv_obj_set_style_bg_opa(s_ens_page_overview, LV_OPA_TRANSP, 0);
lv_obj_set_style_border_width(s_ens_page_overview, 0, 0);
lv_obj_set_style_pad_all(s_ens_page_overview, 0, 0);
lv_obj_set_scrollable(s_ens_page_overview, false);

lv_obj_t *sub1 = ui_create_label(s_ens_page_overview, "AIR QUALITY OVERVIEW", &lv_font_montserrat_14, COLOR_MUTED);
lv_obj_align(sub1, LV_ALIGN_TOP_MID, 0, 0);

detail_primary_val = ui_create_label(s_ens_page_overview, "--", &lv_font_montserrat_32, COLOR_WHITE);
lv_obj_align(detail_primary_val, LV_ALIGN_TOP_MID, 0, 20);

s_ens_aqi_cat_lbl = ui_create_label(s_ens_page_overview, "UNAVAILABLE (SCALE 1-5)", &lv_font_montserrat_14, COLOR_MUTED);
lv_obj_align(s_ens_aqi_cat_lbl, LV_ALIGN_TOP_MID, 0, 60);

s_ens_tvoc_card = ui_ens_make_metric_card(s_ens_page_overview, "TVOC", "TVOC: -- ppb", COLOR_TEAL, -78, &detail_secondary_val);
s_ens_eco2_card = ui_ens_make_metric_card(s_ens_page_overview, "eCO2 EST.", "eCO2: -- ppm", COLOR_AIR, 78, &detail_tertiary_val);

s_ens_no_data_lbl = ui_create_label(s_ens_page_overview, "NO DATA AVAILABLE", &lv_font_montserrat_14, COLOR_MUTED);
lv_obj_align(s_ens_no_data_lbl, LV_ALIGN_BOTTOM_MID, 0, -20);

s_ens_chart = lv_chart_create(s_ens_page_overview);
lv_obj_set_size(s_ens_chart, 296, 54);
lv_obj_align(s_ens_chart, LV_ALIGN_BOTTOM_MID, 0, 0);
lv_chart_set_type(s_ens_chart, LV_CHART_TYPE_LINE);
lv_chart_set_point_count(s_ens_chart, 20);
lv_chart_set_range(s_ens_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
lv_chart_set_range(s_ens_chart, LV_CHART_AXIS_SECONDARY_Y, 400, 2000);
lv_obj_set_style_bg_color(s_ens_chart, lv_color_hex(COLOR_CARD), 0);
lv_obj_set_style_border_width(s_ens_chart, 0, 0);
lv_obj_set_style_radius(s_ens_chart, 8, 0);
lv_obj_add_flag(s_ens_chart, LV_OBJ_FLAG_HIDDEN);
s_ens_tvoc_series = lv_chart_add_series(s_ens_chart, lv_color_hex(COLOR_TEAL), LV_CHART_AXIS_PRIMARY_Y);
s_ens_eco2_series = lv_chart_add_series(s_ens_chart, lv_color_hex(COLOR_AIR), LV_CHART_AXIS_SECONDARY_Y);

/* Page 2: Advanced Sensor Diagnostics */
s_ens_page_diag = lv_obj_create(screen);
lv_obj_set_size(s_ens_page_diag, 324, 224);
lv_obj_align(s_ens_page_diag, LV_ALIGN_CENTER, 0, -14);
lv_obj_set_style_bg_opa(s_ens_page_diag, LV_OPA_TRANSP, 0);
lv_obj_set_style_border_width(s_ens_page_diag, 0, 0);
lv_obj_set_style_pad_all(s_ens_page_diag, 0, 0);
lv_obj_set_scrollable(s_ens_page_diag, false);
lv_obj_add_flag(s_ens_page_diag, LV_OBJ_FLAG_HIDDEN);

lv_obj_t *sub2 = ui_create_label(s_ens_page_diag, "ADVANCED SENSOR DIAGNOSTICS", &lv_font_montserrat_14, COLOR_MUTED);
lv_obj_align(sub2, LV_ALIGN_TOP_MID, 0, 0);

const char *rs_names[4] = { "RS1", "RS2", "RS3", "RS4" };
int32_t rs_x[2] = { -78, 78 };
int32_t rs_y[2] = { 28, 72 };
for (int i = 0; i < 4; i++)
{
    lv_obj_t *box = lv_obj_create(s_ens_page_diag);
    lv_obj_set_size(box, 146, 38);
    lv_obj_align(box, LV_ALIGN_TOP_MID, rs_x[i % 2], rs_y[i / 2]);
    lv_obj_set_style_bg_color(box, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 8, 0);
    lv_obj_set_style_pad_hor(box, 8, 0);
    lv_obj_set_scrollable(box, false);

    char buf[24];
    snprintf(buf, sizeof(buf), "%s: --", rs_names[i]);
    s_ens_rs_lbl[i] = ui_create_label(box, buf, &lv_font_montserrat_16, COLOR_WHITE);
    lv_obj_center(s_ens_rs_lbl[i]);
}

s_ens_mode_lbl = ui_create_label(s_ens_page_diag, "Mode: --", &lv_font_montserrat_16, COLOR_WHITE);
lv_obj_align(s_ens_mode_lbl, LV_ALIGN_TOP_MID, 0, 126);

s_ens_valid_lbl = ui_create_label(s_ens_page_diag, "Validity: UNAVAILABLE", &lv_font_montserrat_14, COLOR_MUTED);
lv_obj_align(s_ens_valid_lbl, LV_ALIGN_TOP_MID, 0, 156);

/* Single shared status pill inside circular safe arc */
s_ens_status_bar = lv_obj_create(screen);
lv_obj_set_size(s_ens_status_bar, 180, 28);
lv_obj_align(s_ens_status_bar, LV_ALIGN_CENTER, 0, 106);
lv_obj_set_style_bg_color(s_ens_status_bar, lv_color_hex(COLOR_CARD), 0);
lv_obj_set_style_border_width(s_ens_status_bar, 0, 0);
lv_obj_set_style_radius(s_ens_status_bar, 14, 0);
lv_obj_set_scrollable(s_ens_status_bar, false);

detail_status_label = ui_create_label(s_ens_status_bar, "OFFLINE", &lv_font_montserrat_14, COLOR_MUTED);
lv_obj_center(detail_status_label);

/* Paired bottom navigation inside 412x412 radius */
s_ens_page_btn = ui_create_button(screen, "DIAGNOSTICS", 148, 38, ui_ens160_toggle_page_event);
lv_obj_align(s_ens_page_btn, LV_ALIGN_CENTER, -78, 146);

lv_obj_t *back = ui_create_button(screen, "BACK", 104, 38, ui_back_event);
lv_obj_align(back, LV_ALIGN_CENTER, 88, 146);

ui_ens160_set_page(0);
}

void ui_show_mq135(void)
{
    current_screen = SCREEN_MQ135;
    ui_build_detail_layout(
        "MQ135 GAS", COLOR_AIR,
        "SENSOR OUTPUT (5V SCALE)", COLOR_AIR,
        "RAW ADC READING", COLOR_WHITE,
        true
    );
    ui_update();
}

void ui_show_mq4(void)
{
    current_screen = SCREEN_MQ4;
    ui_build_detail_layout(
        "MQ4 METHANE", COLOR_TEMP,
        "SENSOR OUTPUT (5V SCALE)", COLOR_TEMP,
        "RAW ADC READING", COLOR_WHITE,
        true
    );
    ui_update();
}

void ui_show_soil(void)
{
    current_screen = SCREEN_SOIL;
    ui_build_detail_layout(
        "SOIL MOISTURE", COLOR_SOIL,
        "RELATIVE MOISTURE", COLOR_SOIL,
        "ANALOG VOLTAGE", COLOR_PRESSURE,
        true
    );
    ui_update();
}

/* ========================================
 * UI INITIALIZATION AND LIVE REFRESH
 * ======================================== */

esp_err_t ui_init(void)
{
    lv_obj_t *screen = lv_screen_active();
    if (screen == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    lv_obj_add_event_cb(screen, ui_gesture_event, LV_EVENT_GESTURE, NULL);
    lv_indev_t *indev = lv_indev_get_next(NULL);
    while (indev != NULL) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            lv_indev_set_gesture_min_velocity(indev, 2);
        }
        indev = lv_indev_get_next(indev);
    }
    ui_show_home();
    ESP_LOGI(TAG, "E-NOSE interface initialized");
    return ESP_OK;
}

void ui_update(void)
{
if (current_screen == SCREEN_SETTINGS && s_settings_wifi_lbl != NULL)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_WIFI)) {
        lv_label_set_text(s_settings_wifi_lbl, "WI-FI: OFF IN BIOS");
    } else {
        wifi_service_status_t wst = {0};
        if (wifi_service_get_status(&wst) == ESP_OK && wst.connected) {
            lv_label_set_text_fmt(s_settings_wifi_lbl, "WI-FI: %s", wst.ssid);
        } else if (wst.state == WIFI_SERVICE_STATE_CONNECTING) {
            lv_label_set_text(s_settings_wifi_lbl, "WI-FI: CONNECTING...");
        } else {
            lv_label_set_text(s_settings_wifi_lbl, "WI-FI: TAP TO OPEN");
        }
    }
    return;
}

if (current_screen == SCREEN_WIFI)
{
    wifi_service_status_t wst = {0};
    esp_err_t werr = wifi_service_get_status(&wst);
    if (werr == ESP_OK) {
        const char *st_str = "READY";
        switch (wst.state) {
            case WIFI_SERVICE_STATE_OFF:          st_str = "OFF"; break;
            case WIFI_SERVICE_STATE_SCANNING:     st_str = "SCANNING..."; break;
            case WIFI_SERVICE_STATE_CONNECTING:   st_str = "CONNECTING..."; break;
            case WIFI_SERVICE_STATE_CONNECTED:    st_str = "CONNECTED"; break;
            case WIFI_SERVICE_STATE_DISCONNECTED: st_str = "DISCONNECTED"; break;
            case WIFI_SERVICE_STATE_ERROR:        st_str = "ERROR"; break;
            default:                              st_str = "READY"; break;
        }
        if (s_wifi_status_lbl != NULL) {
            if (wst.connected) {
                lv_label_set_text_fmt(s_wifi_status_lbl, "%s (%s)", st_str, wst.ssid);
            } else {
                lv_label_set_text_fmt(s_wifi_status_lbl, "State: %s (%u)", st_str, (unsigned int)wst.network_count);
            }
        }
        if (s_wifi_ip_lbl != NULL) {
            if (wst.connected) {
                lv_label_set_text_fmt(s_wifi_ip_lbl, "IP: %s | %ddBm", wst.ip_address, wst.rssi);
            } else {
                lv_label_set_text(s_wifi_ip_lbl, "IP: Not Connected");
            }
        }
        if (!wst.scanning && !wst.scan_complete && wst.state == WIFI_SERVICE_STATE_IDLE) {
            wifi_service_start_scan();
        }
        if (!wst.scanning && wst.scan_complete && !s_wifi_list_populated) {
            ui_wifi_populate_scan_list();
        }
    } else if (s_wifi_status_lbl != NULL) {
        lv_label_set_text_fmt(s_wifi_status_lbl, "Svc Err: %s", esp_err_to_name(werr));
    }
    return;
}
if (current_screen == SCREEN_OTA && s_ota_module_mode)
{
    module_ota_status_t mst = {0};
    if (module_ota_get_status(&mst) == ESP_OK)
    {
        uint32_t col = COLOR_WHITE;
        if (mst.state == MOD_OTA_CHECKING || mst.state == MOD_OTA_DOWNLOADING || mst.state == MOD_OTA_VERIFYING || mst.state == MOD_OTA_ACTIVATING) col = COLOR_TEAL;
        else if (mst.state == MOD_OTA_UPDATE_AVAILABLE || mst.state == MOD_OTA_SUCCESS || mst.state == MOD_OTA_UP_TO_DATE) col = COLOR_SOIL;
        else if (mst.state == MOD_OTA_FAILED) col = COLOR_ERROR;

        if (s_ota_state_lbl != NULL)
        {
            lv_label_set_text(s_ota_state_lbl, mst.message);
            lv_obj_set_style_text_color(s_ota_state_lbl, lv_color_hex(col), 0);
        }
        if (s_ota_notes_lbl != NULL)
        {
            if (mst.update_available)
            {
                lv_label_set_text_fmt(s_ota_notes_lbl, "%s (%s) v%s - %lu B", mst.target_name, mst.target_id, mst.latest_version, (unsigned long)mst.package_size);
            }
            else
            {
                lv_label_set_text_fmt(s_ota_notes_lbl, "Active dynamic modules: %u", (unsigned int)module_manager_get_active_count());
            }
        }
        if (s_ota_progress_bar != NULL) lv_bar_set_value(s_ota_progress_bar, mst.progress, LV_ANIM_OFF);
        if (s_ota_progress_lbl != NULL) lv_label_set_text_fmt(s_ota_progress_lbl, "Progress: %u%%", (unsigned int)mst.progress);
        if (s_ota_check_btn != NULL)
        {
            if (mst.running) lv_obj_add_state(s_ota_check_btn, LV_STATE_DISABLED);
            else lv_obj_remove_state(s_ota_check_btn, LV_STATE_DISABLED);
        }
        if (s_ota_install_btn != NULL)
        {
            if (!mst.running && mst.update_available) lv_obj_remove_state(s_ota_install_btn, LV_STATE_DISABLED);
            else lv_obj_add_state(s_ota_install_btn, LV_STATE_DISABLED);
        }
    }
}
else if (current_screen == SCREEN_OTA)
{
    ota_service_status_t ost = {0};
    if (ota_service_get_status(&ost) == ESP_OK)
    {
        uint32_t state_color = COLOR_WHITE;
        switch (ost.state)
        {
            case OTA_SERVICE_CHECKING:
            case OTA_SERVICE_CONNECTING:
            case OTA_SERVICE_DOWNLOADING:
            case OTA_SERVICE_VERIFYING:
                state_color = COLOR_TEAL;
                break;
            case OTA_SERVICE_UPDATE_AVAILABLE:
            case OTA_SERVICE_SUCCESS:
            case OTA_SERVICE_UP_TO_DATE:
                state_color = COLOR_SOIL;
                break;
            case OTA_SERVICE_FAILED:
                state_color = COLOR_ERROR;
                break;
            default:
                state_color = COLOR_WHITE;
                break;
        }

        if (s_ota_state_lbl != NULL)
        {
            lv_label_set_text(s_ota_state_lbl, ost.message);
            lv_obj_set_style_text_color(s_ota_state_lbl, lv_color_hex(state_color), 0);
        }

        if (s_ota_notes_lbl != NULL)
        {
            ota_firmware_info_t info = {0};
            if (ota_service_get_firmware_info(&info) == ESP_OK && info.update_available)
            {
                lv_label_set_text_fmt(
                    s_ota_notes_lbl,
                    "v%s (%.2f MB): %s",
                    info.version,
                    (double)info.size / (1024.0 * 1024.0),
                    (info.release_notes[0] != '\0') ? info.release_notes : "Ready to install"
                );
            }
            else if (ost.state == OTA_SERVICE_DOWNLOADING || ost.state == OTA_SERVICE_VERIFYING)
            {
                lv_label_set_text_fmt(
                    s_ota_notes_lbl,
                    "Transferred: %ld / %ld bytes",
                    (long)ost.bytes_downloaded,
                    (long)ost.total_bytes
                );
            }
            else
            {
                wifi_service_status_t wst = {0};
                bool wifi_ok = (wifi_service_get_status(&wst) == ESP_OK && wst.connected);
                lv_label_set_text(
                    s_ota_notes_lbl,
                    wifi_ok ? "Wi-Fi connected - Ready for OTA" : "Connect Wi-Fi on Page 4 first"
                );
            }
        }

        if (s_ota_progress_bar != NULL)
        {
            lv_bar_set_value(s_ota_progress_bar, ost.progress, LV_ANIM_OFF);
        }
        if (s_ota_progress_lbl != NULL)
        {
            lv_label_set_text_fmt(s_ota_progress_lbl, "Progress: %u%%", (unsigned int)ost.progress);
        }

        if (s_ota_check_btn != NULL)
        {
            if (ost.running)
                lv_obj_add_state(s_ota_check_btn, LV_STATE_DISABLED);
            else
                lv_obj_remove_state(s_ota_check_btn, LV_STATE_DISABLED);
        }

        if (s_ota_install_btn != NULL)
        {
            if (!ost.running && ost.update_available)
                lv_obj_remove_state(s_ota_install_btn, LV_STATE_DISABLED);
            else
                lv_obj_add_state(s_ota_install_btn, LV_STATE_DISABLED);
        }

        if (s_ota_back_btn != NULL)
        {
            bool flashing = ost.running &&
                            (ost.state == OTA_SERVICE_CONNECTING ||
                             ost.state == OTA_SERVICE_DOWNLOADING ||
                             ost.state == OTA_SERVICE_VERIFYING ||
                             ost.state == OTA_SERVICE_SUCCESS);
            if (flashing)
                lv_obj_add_state(s_ota_back_btn, LV_STATE_DISABLED);
            else
                lv_obj_remove_state(s_ota_back_btn, LV_STATE_DISABLED);
        }
    }
    return;
}

/* ---- 1. INDIVIDUAL SENSOR DETAIL SCREENS ---- */
    if (current_screen == SCREEN_BMP280)
    {
        bmp280_data_t bmp = {0};
        data_manager_get_bmp280(&bmp);
        bool data_ok = bmp.valid && is_fresh(bmp.timestamp_ms, BMP280_STALE_TIMEOUT_MS);

        if (data_ok)
        {
            lv_label_set_text_fmt(detail_primary_val, "%.2f C", bmp.temperature_c);
            lv_label_set_text_fmt(detail_secondary_val, "%.2f hPa", bmp.pressure_hpa);
        }
        else
        {
            lv_label_set_text(detail_primary_val, "--");
            lv_label_set_text(detail_secondary_val, "--");
        }

        if (detail_status_label != NULL)
        {
            module_health_t health = {0};
            if (health_monitor_get_health(MODULE_BMP280, &health) == ESP_OK)
            {
                const char *status_text = "OFFLINE";
                uint32_t status_col = COLOR_ERROR;

                if (health.state == MODULE_RUNNING && data_ok)
                {
                    status_text = "ONLINE";
                    status_col = COLOR_SOIL;
                }
                else if (health.state == MODULE_DEGRADED ||
                         health.state == MODULE_FAILED ||
                         health.state == MODULE_RECOVERING)
                {
                    status_text = "ERROR";
                    status_col = COLOR_TEMP;
                }

                lv_label_set_text_fmt(detail_status_label, "Sensor Status: %s", status_text);
                lv_obj_set_style_text_color(detail_status_label, lv_color_hex(status_col), 0);
            }
        }
        return;
    }

    if (current_screen == SCREEN_DHT11)
    {
        dht11_data_t dht = {0};
        data_manager_get_dht11(&dht);

        if (dht.valid && is_fresh(dht.timestamp_ms, DHT11_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(detail_primary_val, "%.1f C", dht.temperature_c);
            lv_label_set_text_fmt(detail_secondary_val, "%.1f %%", dht.humidity_pct);
        }
        else
        {
            lv_label_set_text(detail_primary_val, "-- C");
            lv_label_set_text(detail_secondary_val, "-- %");
        }
        apply_module_status(detail_status_label, MODULE_DHT11, "Status: ");
        return;
    }

    if (current_screen == SCREEN_ENS160)
    {
        ens160_data_t ens = {0};
        data_manager_get_ens160(&ens);
        bool fresh = ens.valid && is_fresh(ens.timestamp_ms, ENS160_STALE_TIMEOUT_MS);

        module_health_t health = {0};
        bool has_health = (health_monitor_get_health(MODULE_ENS160, &health) == ESP_OK);

        bool diag_fresh = (ens.opmode != 0) && is_fresh(ens.timestamp_ms, ENS160_STALE_TIMEOUT_MS);
        bool diag_live = has_health &&
                         (health.state == MODULE_RUNNING || health.state == MODULE_INITIALIZING) &&
                         diag_fresh;

        const char *status_str = "OFFLINE";
        uint32_t status_col = COLOR_ERROR;
        if (has_health)
        {
            if (health.state == MODULE_RUNNING && fresh)
            {
                status_str = "ONLINE";
                status_col = COLOR_SOIL;
            }
            else if (health.state == MODULE_RUNNING || health.state == MODULE_INITIALIZING)
            {
                status_str = "INITIALIZING";
                status_col = COLOR_TEMP;
            }
            else if (health.state == MODULE_DEGRADED ||
                     health.state == MODULE_FAILED ||
                     health.state == MODULE_RECOVERING)
            {
                status_str = "ERROR";
                status_col = COLOR_TEMP;
            }
        }

        if (fresh)
        {
            lv_label_set_text_fmt(detail_primary_val, "%u", (unsigned int)ens.aqi);
            if (s_ens_aqi_cat_lbl != NULL)
            {
                lv_label_set_text(s_ens_aqi_cat_lbl, ens160_aqi_category_name(ens.aqi));
                lv_obj_set_style_text_color(s_ens_aqi_cat_lbl,
                                          lv_color_hex(ens160_aqi_category_color(ens.aqi)), 0);
            }
            lv_label_set_text_fmt(detail_secondary_val, "TVOC: %u ppb", (unsigned int)ens.tvoc_ppb);
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text_fmt(detail_tertiary_val, "eCO2 est.: %u ppm", (unsigned int)ens.eco2_ppm);
            }
            if (s_ens_chart != NULL && s_ens_tvoc_series != NULL && s_ens_eco2_series != NULL)
            {
                lv_chart_set_next_value(s_ens_chart, s_ens_tvoc_series, (int32_t)ens.tvoc_ppb);
                lv_chart_set_next_value(s_ens_chart, s_ens_eco2_series, (int32_t)ens.eco2_ppm);
            }
        }
        else
        {
            lv_label_set_text(detail_primary_val, "--");
            if (s_ens_aqi_cat_lbl != NULL)
            {
                lv_label_set_text(s_ens_aqi_cat_lbl, "UNAVAILABLE");
                lv_obj_set_style_text_color(s_ens_aqi_cat_lbl, lv_color_hex(COLOR_MUTED), 0);
            }
            lv_label_set_text(detail_secondary_val, "TVOC: -- ppb");
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val, "eCO2 est.: -- ppm");
            }
        }

        if (detail_status_label != NULL)
        {
            lv_label_set_text_fmt(detail_status_label, "Status: %s", status_str);
            lv_obj_set_style_text_color(detail_status_label, lv_color_hex(status_col), 0);
        }

        /* Page 2 diagnostics: RS1 (raw log), RS2/RS3 (--), RS4 (Ohms), live OPMODE & validity */
        if (s_ens_rs_lbl[0] != NULL)
        {
            if (diag_live && ens.raw_rs_available)
            {
                lv_label_set_text_fmt(s_ens_rs_lbl[0], "RS1: %u (log)", (unsigned int)ens.rs1_raw);
            }
            else
            {
                lv_label_set_text(s_ens_rs_lbl[0], "RS1: --");
            }
        }
        if (s_ens_rs_lbl[1] != NULL)
        {
            lv_label_set_text(s_ens_rs_lbl[1], "RS2: --");
        }
        if (s_ens_rs_lbl[2] != NULL)
        {
            lv_label_set_text(s_ens_rs_lbl[2], "RS3: --");
        }
        if (s_ens_rs_lbl[3] != NULL)
        {
            if (diag_live && ens.raw_rs_available && ens.rs4_ohms > 0.0f)
            {
                if (ens.rs4_ohms >= 1000.0f)
                {
                    lv_label_set_text_fmt(s_ens_rs_lbl[3], "RS4: %.2f kOhm", ens.rs4_ohms / 1000.0f);
                }
                else
                {
                    lv_label_set_text_fmt(s_ens_rs_lbl[3], "RS4: %.0f Ohm", ens.rs4_ohms);
                }
            }
            else
            {
                lv_label_set_text(s_ens_rs_lbl[3], "RS4: --");
            }
        }
        if (s_ens_mode_lbl != NULL)
        {
            if (diag_live)
            {
                const char *mode_name = "UNKNOWN";
                if (ens.opmode == 0x00) mode_name = "DEEP SLEEP";
                else if (ens.opmode == 0x01) mode_name = "IDLE";
                else if (ens.opmode == 0x02) mode_name = "STANDARD";
                lv_label_set_text_fmt(s_ens_mode_lbl, "Mode: %s (0x%02X)",
                                      mode_name, (unsigned int)ens.opmode);
            }
            else
            {
                lv_label_set_text(s_ens_mode_lbl, "Mode: --");
            }
        }
        if (s_ens_valid_lbl != NULL)
        {
            if (diag_live)
            {
                const char *val_name = "INVALID";
                if (ens.validity == 0) val_name = "NORMAL";
                else if (ens.validity == 1) val_name = "WARM-UP";
                else if (ens.validity == 2) val_name = "INIT START-UP";
                lv_label_set_text_fmt(s_ens_valid_lbl, "Validity: %s (flag %u)",
                                      val_name, (unsigned int)ens.validity);
            }
            else
            {
                lv_label_set_text(s_ens_valid_lbl, "Validity: UNAVAILABLE");
            }
        }
        return;
    }

    if (current_screen == SCREEN_MQ135)
    {
        mq_sensor_data_t mq = {0};
        data_manager_get_mq135(&mq);

        if (mq.valid && is_fresh(mq.timestamp_ms, ANALOG_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(detail_primary_val, "%lu mV", (unsigned long)mq.sensor_mv);
            lv_label_set_text_fmt(detail_secondary_val, "%lu / 4095", (unsigned long)mq.raw_adc);
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val,
                                  mq.warmed_up ? "Heater: Ready (Pin 3.3V scaled)"
                                               : "Heater: Warming up (30s)...");
            }
        }
        else
        {
            lv_label_set_text(detail_primary_val, "-- mV");
            lv_label_set_text(detail_secondary_val, "-- / 4095");
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val, "Heater: Waiting for sensor");
            }
        }
        apply_module_status(detail_status_label, MODULE_MQ135, "Status: ");
        return;
    }

    if (current_screen == SCREEN_MQ4)
    {
        mq_sensor_data_t mq = {0};
        data_manager_get_mq4(&mq);

        if (mq.valid && is_fresh(mq.timestamp_ms, ANALOG_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(detail_primary_val, "%lu mV", (unsigned long)mq.sensor_mv);
            lv_label_set_text_fmt(detail_secondary_val, "%lu / 4095", (unsigned long)mq.raw_adc);
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val,
                                  mq.warmed_up ? "Heater: Ready (Pin 3.3V scaled)"
                                               : "Heater: Warming up (30s)...");
            }
        }
        else
        {
            lv_label_set_text(detail_primary_val, "-- mV");
            lv_label_set_text(detail_secondary_val, "-- / 4095");
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val, "Heater: Waiting for sensor");
            }
        }
        apply_module_status(detail_status_label, MODULE_MQ4, "Status: ");
        return;
    }

    if (current_screen == SCREEN_SOIL)
    {
        soil_data_t soil = {0};
        data_manager_get_soil(&soil);

        if (soil.valid && is_fresh(soil.timestamp_ms, ANALOG_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(detail_primary_val, "%.1f %%", soil.moisture_pct);
            lv_label_set_text_fmt(detail_secondary_val, "%lu mV", (unsigned long)soil.voltage_mv);
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text_fmt(detail_tertiary_val, "Raw ADC: %lu / 4095",
                                      (unsigned long)soil.raw_adc);
            }
        }
        else
        {
            lv_label_set_text(detail_primary_val, "-- %");
            lv_label_set_text(detail_secondary_val, "-- mV");
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val, "Raw ADC: -- / 4095");
            }
        }
        apply_module_status(detail_status_label, MODULE_SOIL, "Status: ");
        return;
    }

    /* ---- 2. DASHBOARD CARDS (3 PAGES x 2 CARDS) ---- */
    if (current_screen != SCREEN_DASHBOARD)
    {
        return;
    }

    if (current_page == 0)
    {
        bmp280_data_t bmp = {0};
        data_manager_get_bmp280(&bmp);
        apply_module_status(card_top.status, MODULE_BMP280, NULL);

        if (bmp.valid && is_fresh(bmp.timestamp_ms, BMP280_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(card_top.line1, "Temperature: %.2f C", bmp.temperature_c);
            lv_label_set_text_fmt(card_top.line2, "Pressure: %.1f hPa", bmp.pressure_hpa);
        }
        else
        {
            lv_label_set_text(card_top.line1, "Temperature: -- C");
            lv_label_set_text(card_top.line2, "Pressure: -- hPa");
        }

        dht11_data_t dht = {0};
        data_manager_get_dht11(&dht);
        apply_module_status(card_bottom.status, MODULE_DHT11, NULL);

        if (dht.valid && is_fresh(dht.timestamp_ms, DHT11_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(card_bottom.line1, "Temperature: %.1f C", dht.temperature_c);
            lv_label_set_text_fmt(card_bottom.line2, "Humidity: %.1f %%", dht.humidity_pct);
        }
        else
        {
            lv_label_set_text(card_bottom.line1, "Temperature: -- C");
            lv_label_set_text(card_bottom.line2, "Humidity: -- %");
        }
    }
    else if (current_page == 1)
    {
        ens160_data_t ens = {0};
        data_manager_get_ens160(&ens);
        apply_module_status(card_top.status, MODULE_ENS160, NULL);

        if (ens.valid && is_fresh(ens.timestamp_ms, ENS160_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(card_top.line1, "AQI: %u | eCO2: %u ppm", ens.aqi, ens.eco2_ppm);
            lv_label_set_text_fmt(card_top.line2, "TVOC: %u ppb", ens.tvoc_ppb);
        }
        else
        {
            lv_label_set_text(card_top.line1, "AQI: -- | eCO2: -- ppm");
            lv_label_set_text(card_top.line2, "TVOC: -- ppb");
        }

        mq_sensor_data_t mq135 = {0};
        data_manager_get_mq135(&mq135);
        apply_module_status(card_bottom.status, MODULE_MQ135, NULL);

        if (mq135.valid && is_fresh(mq135.timestamp_ms, ANALOG_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(
                card_bottom.line1,
                "Sensor: %lu mV (ADC %lu)",
                (unsigned long)mq135.sensor_mv,
                (unsigned long)mq135.raw_adc
            );
            lv_label_set_text(
                card_bottom.line2,
                mq135.warmed_up ? "Heater: Ready" : "Heater: Warming up..."
            );
        }
        else
        {
            lv_label_set_text(card_bottom.line1, "Sensor: -- mV (ADC --)");
            lv_label_set_text(card_bottom.line2, "Heater: Waiting");
        }
    }
    else if (current_page == 2)
    {
        mq_sensor_data_t mq4 = {0};
        data_manager_get_mq4(&mq4);
        apply_module_status(card_top.status, MODULE_MQ4, NULL);

        if (mq4.valid && is_fresh(mq4.timestamp_ms, ANALOG_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(
                card_top.line1,
                "Sensor: %lu mV (ADC %lu)",
                (unsigned long)mq4.sensor_mv,
                (unsigned long)mq4.raw_adc
            );
            lv_label_set_text(
                card_top.line2,
                mq4.warmed_up ? "Heater: Ready" : "Heater: Warming up..."
            );
        }
        else
        {
            lv_label_set_text(card_top.line1, "Sensor: -- mV (ADC --)");
            lv_label_set_text(card_top.line2, "Heater: Waiting");
        }

        soil_data_t soil = {0};
        data_manager_get_soil(&soil);
        apply_module_status(card_bottom.status, MODULE_SOIL, NULL);

        if (soil.valid && is_fresh(soil.timestamp_ms, ANALOG_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(card_bottom.line1, "Moisture: %.1f %%", soil.moisture_pct);
            lv_label_set_text_fmt(card_bottom.line2, "Voltage: %lu mV", (unsigned long)soil.voltage_mv);
        }
        else
        {
            lv_label_set_text(card_bottom.line1, "Moisture: -- %");
            lv_label_set_text(card_bottom.line2, "Voltage: -- mV");
        }
    }
else if (current_page == 3)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_WIFI))
    {
        lv_label_set_text(card_top.status, "LOCKED");
        lv_obj_set_style_text_color(card_top.status, lv_color_hex(COLOR_ERROR), 0);
        lv_label_set_text(card_top.line1, "Radio: Disabled in BIOS");
        lv_label_set_text(card_top.line2, "Enable in BIOS Setup to use");
    }
    else
    {
        wifi_service_status_t wst = {0};
        if (wifi_service_get_status(&wst) == ESP_OK)
        {
            if (wst.connected)
            {
                lv_label_set_text(card_top.status, "CONNECTED");
                lv_obj_set_style_text_color(card_top.status, lv_color_hex(COLOR_SOIL), 0);
                lv_label_set_text_fmt(card_top.line1, "SSID: %s (%ddBm)", wst.ssid, wst.rssi);
                lv_label_set_text_fmt(card_top.line2, "IP: %s", wst.ip_address);
            }
            else if (wst.state == WIFI_SERVICE_STATE_SCANNING)
            {
                lv_label_set_text(card_top.status, "SCANNING");
                lv_obj_set_style_text_color(card_top.status, lv_color_hex(COLOR_TEAL), 0);
                lv_label_set_text(card_top.line1, "Searching nearby APs...");
                lv_label_set_text(card_top.line2, "Tap to open Wi-Fi");
            }
            else if (wst.state == WIFI_SERVICE_STATE_CONNECTING)
            {
                lv_label_set_text(card_top.status, "CONNECTING");
                lv_obj_set_style_text_color(card_top.status, lv_color_hex(COLOR_TEMP), 0);
                lv_label_set_text_fmt(card_top.line1, "Target: %s", wst.ssid);
                lv_label_set_text(card_top.line2, "Acquiring IP...");
            }
            else
            {
                lv_label_set_text(card_top.status, "READY");
                lv_obj_set_style_text_color(card_top.status, lv_color_hex(COLOR_TEAL), 0);
                lv_label_set_text(card_top.line1, "Radio: Enabled");
                lv_label_set_text(card_top.line2, "Tap to scan & connect");
            }
        }
                else
        {
            lv_label_set_text(card_top.status, "OFFLINE");
            lv_obj_set_style_text_color(card_top.status, lv_color_hex(COLOR_MUTED), 0);
            lv_label_set_text(card_top.line1, "Service not ready");
            lv_label_set_text(card_top.line2, "Check boot logs");
        }
    }

    ota_service_status_t ost = {0};
    if (ota_service_get_status(&ost) == ESP_OK && card_bottom.status != NULL)
    {
        if (ost.running)
        {
            lv_label_set_text(card_bottom.status, "ACTIVE");
            lv_obj_set_style_text_color(card_bottom.status, lv_color_hex(COLOR_TEAL), 0);
        }
        else if (ost.update_available)
        {
            lv_label_set_text(card_bottom.status, "NEW");
            lv_obj_set_style_text_color(card_bottom.status, lv_color_hex(COLOR_SOIL), 0);
        }
        else if (ost.state == OTA_SERVICE_FAILED)
        {
            lv_label_set_text(card_bottom.status, "ERROR");
            lv_obj_set_style_text_color(card_bottom.status, lv_color_hex(COLOR_ERROR), 0);
        }
        else
        {
            lv_label_set_text(card_bottom.status, "READY");
            lv_obj_set_style_text_color(card_bottom.status, lv_color_hex(COLOR_PRESSURE), 0);
        }
        lv_label_set_text(card_bottom.line2, ost.message);
    }
}
}




















