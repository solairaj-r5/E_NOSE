#include "module_ota_service.h"
#include "module_manager.h"
#include "module_abi.h"
#include "module_pubkey.h"
#include "ota_lock.h"
#include "wifi_service.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_wifi.h"
#include "esp_heap_caps.h"
#include "esp_app_desc.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"
#include "mbedtls/pk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "MOD_OTA";

typedef struct
{
    bool valid;
    char id[20];
    char name[32];
    char version[16];
    char url[256];
    uint32_t size;
    char sha256[65];
    char signature[192];
} staged_manifest_entry_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static module_ota_status_t s_status = {
    .state = MOD_OTA_IDLE,
    .message = "Tap CHECK to scan module manifest"
};
static staged_manifest_entry_t s_pending = {0};
static char s_requested_id[20] = {0};
static bool s_auto_install = false;

static void set_status(module_ota_state_t st, bool running, uint8_t prog, const char *msg)
{
    portENTER_CRITICAL(&s_lock);
    s_status.state = st;
    s_status.running = running;
    s_status.progress = prog;
    if (msg != NULL)
    {
        snprintf(s_status.message, sizeof(s_status.message), "%s", msg);
    }
    portEXIT_CRITICAL(&s_lock);
}

static bool parse_semver3(const char *str, int out[3])
{
    if (str == NULL) return false;
    int a = 0, b = 0, c = 0;
    if (sscanf(str, "%d.%d.%d", &a, &b, &c) != 3) return false;
    out[0] = a; out[1] = b; out[2] = c;
    return true;
}

static int compare_semver3(const char *lhs, const char *rhs)
{
    int a[3] = {0}, b[3] = {0};
    if (!parse_semver3(lhs, a) || !parse_semver3(rhs, b)) return 0;
    for (int i = 0; i < 3; i++)
    {
        if (a[i] > b[i]) return 1;
        if (a[i] < b[i]) return -1;
    }
    return 0;
}

static int hex_to_bytes(const char *hex, uint8_t *out, size_t max_out)
{
    size_t len = strlen(hex);
    if (len == 0 || (len % 2) != 0 || (len / 2) > max_out)
    {
        return -1;
    }
    for (size_t i = 0; i < len / 2; i++)
    {
        unsigned int byte = 0;
        if (sscanf(&hex[i * 2], "%2x", &byte) != 1)
        {
            return -1;
        }
        out[i] = (uint8_t)byte;
    }
    return (int)(len / 2);
}

static esp_err_t verify_file_sha256_and_sig(
    const char *path,
    uint32_t expected_size,
    const char *expected_sha256_hex,
    const char *sig_der_hex)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL)
    {
        return ESP_ERR_NOT_FOUND;
    }

    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);

    uint8_t buf[512];
    uint32_t total = 0;
    size_t n = 0;

    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
    {
        mbedtls_sha256_update(&ctx, buf, n);
        total += (uint32_t)n;
    }
    fclose(f);

    if (total != expected_size)
    {
        mbedtls_sha256_free(&ctx);
        ESP_LOGE(TAG, "Module size mismatch: got %lu, expected %lu",
                 (unsigned long)total, (unsigned long)expected_size);
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t digest[32];
    mbedtls_sha256_finish(&ctx, digest);
    mbedtls_sha256_free(&ctx);

    char actual_hex[65];
    for (size_t i = 0; i < 32; i++)
    {
        snprintf(&actual_hex[i * 2], 3, "%02x", digest[i]);
    }
    actual_hex[64] = '\0';

    if (strcasecmp(actual_hex, expected_sha256_hex) != 0)
    {
        ESP_LOGE(TAG, "Module SHA-256 mismatch!");
        return ESP_ERR_INVALID_CRC;
    }

    uint8_t sig_bytes[96];
    int sig_len = hex_to_bytes(sig_der_hex, sig_bytes, sizeof(sig_bytes));
    if (sig_len <= 0)
    {
        ESP_LOGE(TAG, "Malformed ECDSA signature hex");
        return ESP_ERR_INVALID_ARG;
    }

    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    int rc = mbedtls_pk_parse_public_key(&pk,
                                         (const unsigned char *)ENOSE_MODULE_PUBLIC_KEY_PEM,
                                         sizeof(ENOSE_MODULE_PUBLIC_KEY_PEM));
    if (rc != 0)
    {
        mbedtls_pk_free(&pk);
        ESP_LOGE(TAG, "Public key parse failed: -0x%04x", (unsigned int)(-rc));
        return ESP_ERR_INVALID_STATE;
    }

    rc = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, digest, sizeof(digest), sig_bytes, (size_t)sig_len);
    mbedtls_pk_free(&pk);

    if (rc != 0)
    {
        ESP_LOGE(TAG, "ECDSA signature verification FAILED: -0x%04x", (unsigned int)(-rc));
        return ESP_ERR_NOT_ALLOWED;
    }

    ESP_LOGI(TAG, "Module SHA-256 + ECDSA-P256 signature verified");
    return ESP_OK;
}

static esp_err_t download_to_buffer_or_file(const char *url, char **out_buf, const char *out_file, size_t max_bytes)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 15000,
        .buffer_size = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .disable_auto_redirect = true
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL)
    {
        return ESP_FAIL;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK)
    {
        esp_http_client_cleanup(client);
        return err;
    }

    esp_http_client_fetch_headers(client);
    if (esp_http_client_get_status_code(client) != 200)
    {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }

    FILE *fp = NULL;
    char *mem = NULL;
    if (out_file != NULL)
    {
        fp = fopen(out_file, "wb");
        if (fp == NULL)
        {
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            return ESP_FAIL;
        }
    }
    else
    {
        mem = heap_caps_calloc(1, max_bytes + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (mem == NULL)
        {
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            return ESP_ERR_NO_MEM;
        }
    }

    size_t received = 0;
    uint8_t chunk[512];
    while (true)
    {
        int r = esp_http_client_read(client, (char *)chunk, sizeof(chunk));
        if (r < 0)
        {
            err = ESP_FAIL;
            break;
        }
        if (r == 0)
        {
            break;
        }
        if (received + (size_t)r > max_bytes)
        {
            err = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (fp != NULL)
        {
            if (fwrite(chunk, 1, (size_t)r, fp) != (size_t)r)
            {
                err = ESP_FAIL;
                break;
            }
        }
        else
        {
            memcpy(mem + received, chunk, (size_t)r);
        }
        received += (size_t)r;
    }

    if (fp != NULL)
    {
        fclose(fp);
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || received == 0)
    {
        free(mem);
        return (err != ESP_OK) ? err : ESP_FAIL;
    }

    if (out_buf != NULL)
    {
        mem[received] = '\0';
        *out_buf = mem;
    }
    return ESP_OK;
}

static esp_err_t parse_first_available_module(const char *json_str, const char *filter_id, staged_manifest_entry_t *out)
{
    cJSON *root = cJSON_Parse(json_str);
    if (root == NULL)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    cJSON *modules = cJSON_GetObjectItemCaseSensitive(root, "modules");
    if (!cJSON_IsObject(modules))
    {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_RESPONSE;
    }

    const esp_app_desc_t *app = esp_app_get_description();
    esp_err_t result = ESP_ERR_NOT_FOUND;

    cJSON *item = NULL;
    cJSON_ArrayForEach(item, modules)
    {
        if (!cJSON_IsObject(item) || item->string == NULL)
        {
            continue;
        }
        if (filter_id != NULL && filter_id[0] != '\0' && strcmp(item->string, filter_id) != 0)
        {
            continue;
        }

        cJSON *name = cJSON_GetObjectItemCaseSensitive(item, "name");
        cJSON *ver = cJSON_GetObjectItemCaseSensitive(item, "version");
        cJSON *abi = cJSON_GetObjectItemCaseSensitive(item, "abi_version");
        cJSON *min_app = cJSON_GetObjectItemCaseSensitive(item, "min_app_version");
        cJSON *url = cJSON_GetObjectItemCaseSensitive(item, "url");
        cJSON *size = cJSON_GetObjectItemCaseSensitive(item, "size");
        cJSON *sha = cJSON_GetObjectItemCaseSensitive(item, "sha256");
        cJSON *sig = cJSON_GetObjectItemCaseSensitive(item, "signature");

        if (!cJSON_IsString(ver) || !cJSON_IsNumber(abi) ||
            (uint32_t)abi->valuedouble != ENOSE_MODULE_ABI_VERSION ||
            !cJSON_IsString(url) ||
            strncmp(url->valuestring, MODULE_OTA_ALLOWED_PREFIX, strlen(MODULE_OTA_ALLOWED_PREFIX)) != 0 ||
            !cJSON_IsNumber(size) || size->valuedouble <= 0 || size->valuedouble > (192 * 1024) ||
            !cJSON_IsString(sha) || strlen(sha->valuestring) != 64 ||
            !cJSON_IsString(sig))
        {
            continue;
        }

        if (cJSON_IsString(min_app) && app != NULL &&
            compare_semver3(app->version, min_app->valuestring) < 0)
        {
            continue;
        }

        char installed_ver[16] = {0};
        if (module_manager_get_installed_version(item->string, installed_ver, sizeof(installed_ver)) == ESP_OK &&
            compare_semver3(ver->valuestring, installed_ver) <= 0)
        {
            continue;
        }

        memset(out, 0, sizeof(*out));
        out->valid = true;
        snprintf(out->id, sizeof(out->id), "%s", item->string);
        snprintf(out->name, sizeof(out->name), "%s", cJSON_IsString(name) ? name->valuestring : item->string);
        snprintf(out->version, sizeof(out->version), "%s", ver->valuestring);
        snprintf(out->url, sizeof(out->url), "%s", url->valuestring);
        out->size = (uint32_t)size->valuedouble;
        snprintf(out->sha256, sizeof(out->sha256), "%s", sha->valuestring);
        snprintf(out->signature, sizeof(out->signature), "%s", sig->valuestring);
        result = ESP_OK;
        break;
    }

    cJSON_Delete(root);
    return result;
}

static void module_ota_check_task(void *arg)
{
    (void)arg;
    char *manifest_json = NULL;

    set_status(MOD_OTA_CHECKING, true, 15, "Checking modules.json...");
    esp_err_t err = download_to_buffer_or_file(MODULE_OTA_MANIFEST_URL, &manifest_json, NULL, 8192);
    if (err != ESP_OK)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Module manifest unreachable");
        goto done;
    }

    staged_manifest_entry_t entry = {0};
    err = parse_first_available_module(manifest_json, s_requested_id, &entry);
    free(manifest_json);

    if (err == ESP_ERR_NOT_FOUND)
    {
        portENTER_CRITICAL(&s_lock);
        s_pending.valid = false;
        s_status.update_available = false;
        portEXIT_CRITICAL(&s_lock);
        set_status(MOD_OTA_UP_TO_DATE, false, 100, "All modules up to date");
        goto done;
    }
    if (err != ESP_OK)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Invalid module manifest");
        goto done;
    }

    portENTER_CRITICAL(&s_lock);
    s_pending = entry;
    s_status.update_available = true;
    snprintf(s_status.target_id, sizeof(s_status.target_id), "%s", entry.id);
    snprintf(s_status.target_name, sizeof(s_status.target_name), "%s", entry.name);
    snprintf(s_status.latest_version, sizeof(s_status.latest_version), "%s", entry.version);
    s_status.package_size = entry.size;
    portEXIT_CRITICAL(&s_lock);

    char msg[128];
    snprintf(msg, sizeof(msg), "Module '%s' v%s ready", entry.id, entry.version);
    set_status(MOD_OTA_UPDATE_AVAILABLE, false, 100, msg);

    if (s_auto_install)
    {
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        (void)module_ota_install_available();
        vTaskDelete(NULL);
        return;
    }

done:
    (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
    vTaskDelete(NULL);
}

static void module_ota_install_task(void *arg)
{
    (void)arg;
    wifi_ps_type_t prev_ps = WIFI_PS_NONE;
    bool ps_changed = (esp_wifi_get_ps(&prev_ps) == ESP_OK && esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK);

    staged_manifest_entry_t entry = {0};
    portENTER_CRITICAL(&s_lock);
    entry = s_pending;
    portEXIT_CRITICAL(&s_lock);

    if (!entry.valid)
    {
        set_status(MOD_OTA_FAILED, false, 0, "No staged module manifest");
        goto cleanup;
    }

    char staged_elf[48];
    snprintf(staged_elf, sizeof(staged_elf), "%s/%s.elf", MODULE_STAGING_DIR, entry.id);

    set_status(MOD_OTA_DOWNLOADING, true, 35, "Downloading module package...");
    esp_err_t err = download_to_buffer_or_file(entry.url, NULL, staged_elf, 192 * 1024);
    if (err != ESP_OK)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Module download failed");
        goto cleanup;
    }

    set_status(MOD_OTA_VERIFYING, true, 70, "Verifying SHA-256 & ECDSA...");
    err = verify_file_sha256_and_sig(staged_elf, entry.size, entry.sha256, entry.signature);
    if (err != ESP_OK)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Authenticity/SHA check failed");
        goto cleanup;
    }

    set_status(MOD_OTA_ACTIVATING, true, 90, "Activating module...");
    err = module_manager_install_staged(entry.id, staged_elf, NULL);
    if (err != ESP_OK)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Activation failed (rolled back)");
        goto cleanup;
    }

    portENTER_CRITICAL(&s_lock);
    s_status.update_available = false;
    s_pending.valid = false;
    portEXIT_CRITICAL(&s_lock);
    set_status(MOD_OTA_SUCCESS, false, 100, "Module installed & active");

cleanup:
    if (ps_changed)
    {
        esp_wifi_set_ps(prev_ps);
    }
    (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
    vTaskDelete(NULL);
}

esp_err_t module_ota_service_init(void)
{
    return ESP_OK;
}

esp_err_t module_ota_check_manifest(void)
{
    wifi_service_status_t wifi = {0};
    if (wifi_service_get_status(&wifi) != ESP_OK || !wifi.connected)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Connect Wi-Fi first");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = ota_lock_acquire(OTA_LOCK_OWNER_WIFI);
    if (err != ESP_OK)
    {
        return err;
    }

    portENTER_CRITICAL(&s_lock);
    if (s_status.running)
    {
        portEXIT_CRITICAL(&s_lock);
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        return ESP_ERR_INVALID_STATE;
    }
    s_requested_id[0] = '\0';
    s_auto_install = false;
    s_status.running = true;
    s_status.state = MOD_OTA_CHECKING;
    s_status.progress = 5;
    portEXIT_CRITICAL(&s_lock);

    if (xTaskCreatePinnedToCore(module_ota_check_task, "mod_ota_chk", 8192, NULL, 3, NULL, 0) != pdPASS)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Cannot create module check task");
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t module_ota_install_available(void)
{
    esp_err_t err = ota_lock_acquire(OTA_LOCK_OWNER_WIFI);
    if (err != ESP_OK)
    {
        return err;
    }

    portENTER_CRITICAL(&s_lock);
    if (s_status.running || !s_pending.valid || !s_status.update_available)
    {
        portEXIT_CRITICAL(&s_lock);
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        return ESP_ERR_INVALID_STATE;
    }
    s_status.running = true;
    s_status.state = MOD_OTA_DOWNLOADING;
    s_status.progress = 10;
    portEXIT_CRITICAL(&s_lock);

    if (xTaskCreatePinnedToCore(module_ota_install_task, "mod_ota_inst", 8192, NULL, 3, NULL, 0) != pdPASS)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Cannot create module install task");
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t module_ota_check_and_install(const char *module_id)
{
    if (module_id == NULL || strlen(module_id) == 0 || strlen(module_id) >= sizeof(s_requested_id))
    {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_service_status_t wifi = {0};
    if (wifi_service_get_status(&wifi) != ESP_OK || !wifi.connected)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Connect Wi-Fi first");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = ota_lock_acquire(OTA_LOCK_OWNER_WIFI);
    if (err != ESP_OK)
    {
        return err;
    }

    portENTER_CRITICAL(&s_lock);
    if (s_status.running)
    {
        portEXIT_CRITICAL(&s_lock);
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(s_requested_id, sizeof(s_requested_id), "%s", module_id);
    s_auto_install = true;
    s_status.running = true;
    s_status.state = MOD_OTA_CHECKING;
    s_status.progress = 5;
    portEXIT_CRITICAL(&s_lock);

    if (xTaskCreatePinnedToCore(module_ota_check_task, "mod_ota_chk", 8192, NULL, 3, NULL, 0) != pdPASS)
    {
        set_status(MOD_OTA_FAILED, false, 0, "Cannot create module OTA task");
        (void)ota_lock_release(OTA_LOCK_OWNER_WIFI);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t module_ota_get_status(module_ota_status_t *out_status)
{
    if (out_status == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&s_lock);
    *out_status = s_status;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

