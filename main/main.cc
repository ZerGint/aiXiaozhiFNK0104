#include <esp_log.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <cJSON.h>
#include <new>
#include <nvs.h>
#include <nvs_flash.h>
#include <driver/gpio.h>
#include <esp_event.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "application.h"
#include "ota/minimal_updater.h"
#include "system_info.h"

#define TAG "main"

#if CONFIG_SPIRAM
// cJSON builds a tree of many small nodes: below the always-internal malloc
// threshold they all landed in internal RAM, and a large response (radio
// lists, Bandcamp, Audius) could exhaust it. Keep them in PSRAM.
static void* JsonMalloc(size_t size) {
    void* ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return ptr != nullptr ? ptr : malloc(size);
}
#endif

#if CONFIG_SPIRAM && (CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B)
// C++ objects go to PSRAM whatever their size. Below the always-internal
// malloc threshold the strings of the music lists, the 60 ms audio frames
// and the queue blocks all landed in internal RAM and, reallocated while
// music played, cut its largest free block from 24 KB to 9 KB. Wi-Fi, lwIP,
// TLS and FreeRTOS allocate through C malloc and keep the threshold.
// Every operator delete ends in free(), which takes PSRAM blocks too.
static void* PsramNew(size_t size) {
    if (size == 0) size = 1;
    void* ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return ptr != nullptr ? ptr : malloc(size);
}

void* operator new(size_t size) {
    void* ptr = PsramNew(size);
    if (ptr == nullptr) throw std::bad_alloc();
    return ptr;
}

void* operator new[](size_t size) {
    void* ptr = PsramNew(size);
    if (ptr == nullptr) throw std::bad_alloc();
    return ptr;
}

void* operator new(size_t size, const std::nothrow_t&) noexcept { return PsramNew(size); }

void* operator new[](size_t size, const std::nothrow_t&) noexcept { return PsramNew(size); }
#endif

extern "C" void app_main(void)
{
#if CONFIG_SPIRAM
    cJSON_Hooks json_hooks = {JsonMalloc, free};
    cJSON_InitHooks(&json_hooks);
#endif

    // Initialize NVS flash for WiFi configuration
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing NVS flash to fix corruption");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // A requested update is handled before Board/Application creation.  The
    // minimal path never constructs display, audio, LVGL, or protocol objects.
    if (MinimalUpdater::RunIfRequested()) {
        while (true) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    MinimalUpdater::ReportPendingVerification();

    SystemInfo::PrintRamSnapshot("BOOT");
    SystemInfo::StartPeriodicRamLog();

    // Initialize and run the application
    auto& app = Application::GetInstance();
    app.Initialize();
    MinimalUpdater::ValidatePendingUpdate();
    app.Run();  // This function runs the main event loop and never returns
}
