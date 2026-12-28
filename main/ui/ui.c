#include "ui.h"
#include "lvgl.h"
#include "app_config.h"
#include "health_monitor.h"
#include "data_manager.h"
#include "bios_config.h"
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

#define PAGE_COUNT 3

static const char *TAG = "UI";

static int current_page = 0;

typedef enum
{
    SCREEN_HOME,
    SCREEN_BIOS,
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

static void ui_render_dashboard(void);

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
static void ui_soil_event(lv_event_t *e)   { (void)e; ui_show_soil(); }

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

    lv_obj_t *version = ui_create_label(
        screen, "v" APP_VERSION, &lv_font_montserrat_14, COLOR_MUTED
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
        lv_obj_align(dot, LV_ALIGN_CENTER, (i - 1) * 20, 125);
    }

    lv_obj_t *home = ui_create_button(screen, "HOME", 100, 34, ui_home_event);
    lv_obj_align(home, LV_ALIGN_CENTER, 0, 168);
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

void ui_show_ens160(void)
{
    current_screen = SCREEN_ENS160;
    ui_build_detail_layout(
        "ENS160", COLOR_AIR,
        "AIR QUALITY (AQI)", COLOR_AIR,
        "TVOC CONCENTRATION", COLOR_TEAL,
        true
    );
    ui_update();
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
    ui_show_home();
    ESP_LOGI(TAG, "E-NOSE interface initialized");
    return ESP_OK;
}

void ui_update(void)
{
    /* ---- 1. INDIVIDUAL SENSOR DETAIL SCREENS ---- */
    if (current_screen == SCREEN_BMP280)
    {
        bmp280_data_t bmp = {0};
        data_manager_get_bmp280(&bmp);

        if (bmp.valid && is_fresh(bmp.timestamp_ms, BMP280_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(detail_primary_val, "%.2f C", bmp.temperature_c);
            lv_label_set_text_fmt(detail_secondary_val, "%.1f hPa", bmp.pressure_hpa);
        }
        else
        {
            lv_label_set_text(detail_primary_val, "-- C");
            lv_label_set_text(detail_secondary_val, "-- hPa");
        }
        apply_module_status(detail_status_label, MODULE_BMP280, "Status: ");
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

        if (ens.valid && is_fresh(ens.timestamp_ms, ENS160_STALE_TIMEOUT_MS))
        {
            lv_label_set_text_fmt(detail_primary_val, "%u (%s)",
                                  ens.aqi, get_aqi_rating_text(ens.aqi));
            lv_label_set_text_fmt(detail_secondary_val, "%u ppb", ens.tvoc_ppb);
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text_fmt(detail_tertiary_val, "eCO2: %u ppm", ens.eco2_ppm);
            }
        }
        else
        {
            lv_label_set_text(detail_primary_val, "--");
            lv_label_set_text(detail_secondary_val, "-- ppb");
            if (detail_tertiary_val != NULL)
            {
                lv_label_set_text(detail_tertiary_val, "eCO2: -- ppm");
            }
        }
        apply_module_status(detail_status_label, MODULE_ENS160, "Status: ");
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
}







