#include "music_player.h"

#include <cJSON.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "application.h"
#include "board.h"
#include "mcp_server.h"

#define TAG "MusicPlayer"

namespace {

std::atomic<bool> busy{false};

std::string UrlEncode(const std::string& in) {
    std::string out;
    for (unsigned char c : in) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += c;
        } else {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

bool Search(const std::string& query, std::string& url, std::string& title) {
    auto http = Board::GetInstance().GetNetwork()->CreateHttp(0);
    if (!http) {
        return false;
    }
    http->SetTimeout(20000);
    http->SetHeader("X-Api-Key", MUSIC_API_KEY);
    if (!http->Open("GET", std::string(MUSIC_API_URL) + "?q=" + UrlEncode(query))) {
        return false;
    }
    auto status = http->GetStatusCode();
    if (!status || *status != 200) {
        http->Close();
        return false;
    }
    std::string body = http->ReadAll();
    http->Close();

    cJSON* root = cJSON_Parse(body.c_str());
    cJSON* u = cJSON_GetObjectItem(root, "url");
    cJSON* t = cJSON_GetObjectItem(root, "title");
    bool ok = cJSON_IsString(u) && cJSON_IsString(t);
    if (ok) {
        url = u->valuestring;
        title = t->valuestring;
    }
    cJSON_Delete(root);
    return ok;
}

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
    {
        auto* query = static_cast<std::string*>(arg);
        std::string url, title;
        if (Search(*query, url, title)) {
            PlayWhenIdle(url, title);
        } else {
            ESP_LOGW(TAG, "Song not found or server error");
            auto& app = Application::GetInstance();
            app.Schedule([&app]() { app.Alert("Music", "Không tìm được bài hát", "sad"); });
        }
        delete query;
    }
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
