
#include "music_manager.h"

#include "music_service.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <mutex>
#include <string>

#include "application.h"

#define TAG "MusicPlayer"

namespace {

std::mutex manager_mutex;
std::string pending_query;
bool worker_running = false;

// Mỗi yêu cầu mới tăng generation.
// Worker cũ sẽ tự bỏ kết quả khi generation thay đổi.
std::atomic<uint32_t> request_generation{0};

void PlayWhenIdle(const std::string& url,
                  const std::string& title,
                  uint32_t generation) {
    auto& app = Application::GetInstance();
    int listening_ms = 0;

    // Chờ thiết bị sẵn sàng và worker HTTP cũ kết thúc.
    for (int waited = 0; waited < 30000; waited += 200) {
        if (request_generation.load() != generation) {
            ESP_LOGI(TAG, "Playback request superseded");
            return;
        }

        vTaskDelay(pdMS_TO_TICKS(200));

        if (request_generation.load() != generation) {
            return;
        }

        auto state = app.GetDeviceState();

        if (state == kDeviceStateIdle && !app.IsNotificationBusy()) {
            app.PlayMusic(url, title);

            // Chờ Application bắt đầu phát.
            bool started = false;

            for (int startup_wait = 0; startup_wait < 10000;
                 startup_wait += 100) {
                if (request_generation.load() != generation) {
                    return;
                }

                vTaskDelay(pdMS_TO_TICKS(100));

                if (app.GetDeviceState() == kDeviceStateNotifying) {
                    started = true;
                    break;
                }
            }

            if (!started) {
                ESP_LOGW(TAG, "Music playback did not start");
                return;
            }

            ESP_LOGI(TAG, "Now playing: %s", title.c_str());

            // Chờ bài hát kết thúc hoặc có yêu cầu thay bài.
            while (app.GetDeviceState() == kDeviceStateNotifying &&
                   request_generation.load() == generation) {
                vTaskDelay(pdMS_TO_TICKS(200));
            }

            ESP_LOGI(TAG, "Playback stopped or finished");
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
    (void)arg;

    auto& app = Application::GetInstance();

    while (true) {
        std::string query;
        uint32_t generation = 0;

        {
            std::lock_guard<std::mutex> lock(manager_mutex);

            if (pending_query.empty()) {
                worker_running = false;
                break;
            }

            query.swap(pending_query);
            generation = request_generation.load();
        }

        ESP_LOGI(TAG, "Searching music: %s", query.c_str());

        MusicTrack track;

        if (SearchMusic(query, track)) {
            // Bỏ kết quả tìm kiếm cũ nếu đã có yêu cầu mới.
            if (request_generation.load() == generation) {
                ESP_LOGI(TAG, "Found: %s", track.title.c_str());
                PlayWhenIdle(track.url, track.title, generation);
            }
        } else if (request_generation.load() == generation) {
            ESP_LOGW(TAG, "Song not found or server error");

            app.Schedule([&app]() {
                app.Alert("Music", "Không tìm được bài hát", "sad");
            });
        }

        // Nếu có yêu cầu mới, vòng lặp sẽ lấy yêu cầu mới nhất.
    }

    vTaskDelete(nullptr);
}

}  // namespace

bool PlayMusicAsync(const std::string& query) {
    if (query.empty()) {
        return false;
    }

    bool accepted = false;

    {
        std::lock_guard<std::mutex> lock(manager_mutex);

        // Chỉ giữ yêu cầu mới nhất.
        pending_query = query;
        request_generation.fetch_add(1);

        if (!worker_running) {
            worker_running = true;

            if (xTaskCreate(Worker, "music_search", 6144,
                            nullptr, 3, nullptr) != pdPASS) {
                worker_running = false;
                pending_query.clear();
                ESP_LOGE(TAG, "Failed to create music worker");
                return false;
            }
        }

        accepted = true;
    }

    if (accepted) {
        ESP_LOGI(TAG, "New music request: %s", query.c_str());

        // Yêu cầu dừng bài đang phát.
        //app_placeholder:
        Application::GetInstance().StopMusicPlayback();
    }

    return accepted;
}
