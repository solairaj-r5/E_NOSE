#include "app.h"
#include "esp_log.h"
#include "esp_err.h"

/* ================= INTERNAL VARIABLES ================= */

static const char *TAG = "MAIN";

/* ================= APPLICATION ENTRY POINT ================= */

void app_main(void)
{
    ESP_LOGI(TAG, "E-NOSE firmware booting");

    /* Initialize application */

    esp_err_t ret = app_init();

    if (ret != ESP_OK)
    {
        ESP_LOGE(
            TAG,
            "Application initialization failed: %s",
            esp_err_to_name(ret)
        );

        return;
    }

    /* Start application services */

    ret = app_start();

    if (ret != ESP_OK)
    {
        ESP_LOGE(
            TAG,
            "Application startup failed: %s",
            esp_err_to_name(ret)
        );

        return;
    }

    /* Start application supervision */

    app_run();

    ESP_LOGW(TAG, "Application execution ended");
}

