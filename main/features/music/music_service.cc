#include "music_service.h"

#include <cJSON.h>

#include <cctype>
#include <cstdio>
#include <string>

#include "board.h"
#include "music_player.h"

namespace {

std::string UrlEncode(const std::string& input) {
    std::string output;

    for (unsigned char c : input) {
        if (std::isalnum(c) || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            output += static_cast<char>(c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            output += hex;
        }
    }

    return output;
}

}  // namespace

bool SearchMusic(const std::string& query, MusicTrack& track) {
    auto http = Board::GetInstance().GetNetwork()->CreateHttp(0);
    if (!http) {
        return false;
    }

    http->SetTimeout(20000);
    http->SetHeader("X-Api-Key", MUSIC_API_KEY);

    const std::string url =
        std::string(MUSIC_API_URL) + "?q=" + UrlEncode(query);

    if (!http->Open("GET", url)) {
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
    if (root == nullptr) {
        return false;
    }

    cJSON* url_item = cJSON_GetObjectItem(root, "url");
    cJSON* title_item = cJSON_GetObjectItem(root, "title");

    const bool success =
        cJSON_IsString(url_item) &&
        cJSON_IsString(title_item);

    if (success) {
        track.url = url_item->valuestring;
        track.title = title_item->valuestring;
    }

    cJSON_Delete(root);
    return success;
}