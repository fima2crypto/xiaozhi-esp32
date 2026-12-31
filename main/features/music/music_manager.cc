#include "music_manager.h"

#include "music_service.h"


#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>

#include <string>

#include "application.h"

#include "mcp_server.h"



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
        listening_ms = state == kDeviceStateListening ? listening_ms + 200 : 0;
        if (listening_ms == 3000) {
            app.ToggleChatState();  // đang nghe -> đóng kênh -> rảnh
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

void RegisterMusicTool() {
    McpServer::GetInstance().AddTool(
        "self.music.play",
        "Play a song when the user asks for music. `query` is the song title and/or artist, "
        "keep Vietnamese diacritics. Playback starts after you finish a very short reply.",
        PropertyList({Property("query", kPropertyTypeString)}),
        [](const PropertyList& properties) -> ReturnValue {
            if (busy.exchange(true)) {
                return false;
            }
            auto* query = new std::string(properties["query"].value<std::string>());
            if (xTaskCreate(Worker, "music_search", 6144, query, 3, nullptr) != pdPASS) {
                delete query;
                busy = false;
                return false;
            }
            return true;
        });
}
