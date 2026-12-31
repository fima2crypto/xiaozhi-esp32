#include "music_manager.h"

#include "music_service.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <string>

#include "application.h"

#define TAG "MusicPlayer"

namespace {

std::atomic<bool> busy{false};

// Chờ trợ lý nói xong, đóng phiên trò chuyện, rồi mới phát
void PlayWhenIdle(const std::string& url, const std::string& title) {
    auto& app = Application::GetInstance();
    int listening_ms = 0;

    for (int waited = 0; waited < 30000; waited += 200) {
        vTaskDelay(pdMS_TO_TICKS(200));

        auto state = app.GetDeviceState();

        if (state == kDeviceStateIdle) {
            app.PlayMusic(url, title);
            return;
        }

        listening_ms = state == kDeviceStateListening
                           ? listening_ms + 200
                           : 0;

        if (listening_ms == 3000) {
            app.ToggleChatState();
        }
    }

    ESP_LOGW(TAG, "Device still busy, song dropped");
}

void Worker(void* arg) {
    auto* query = static_cast<std::string*>(arg);

    MusicTrack track;

    if (SearchMusic(*query, track)) {
        PlayWhenIdle(track.url, track.title);
    } else {
        ESP_LOGW(TAG, "Song not found or server error");

        auto& app = Application::GetInstance();
        app.Schedule([&app]() {
            app.Alert("Music", "Không tìm được bài hát", "sad");
        });
    }

    delete query;
    busy = false;
    vTaskDelete(nullptr);
}

}  // namespace

bool PlayMusicAsync(const std::string& query) {
    if (busy.exchange(true)) {
        return false;
    }

    auto* task_query = new std::string(query);

    if (xTaskCreate(Worker, "music_search", 6144,
                    task_query, 3, nullptr) != pdPASS) {
        delete task_query;
        busy = false;
        return false;
    }

    return true;
}
