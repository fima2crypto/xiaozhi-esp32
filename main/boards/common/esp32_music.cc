#include "esp32_music.h"
#include "board.h"
#include "system_info.h"
#include "audio/audio_codec.h"
#include "application.h"
#include "display/display.h"

#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>

#define TAG "Esp32Music"

Esp32Music::Esp32Music() {
    state_mutex_ = xSemaphoreCreateMutex();
    lyrics_mutex_ = xSemaphoreCreateMutex();
    InitRingBuffer();
    InitMp3Decoder();
    ESP_LOGI(TAG, "Esp32Music initialized (PSRAM RingBuffer: %u KB)", (unsigned)(kRingBufferSize / 1024));
}

Esp32Music::~Esp32Music() {
    StopStreaming();
    FreeMp3Decoder();
    FreeRingBuffer();
    if (state_mutex_) vSemaphoreDelete(state_mutex_);
    if (lyrics_mutex_) vSemaphoreDelete(lyrics_mutex_);
}

bool Esp32Music::InitRingBuffer() {
    if (ring_buffer_) return true;

    ring_buffer_struct_ = (StaticRingbuffer_t*)heap_caps_malloc(
        sizeof(StaticRingbuffer_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ring_buffer_storage_ = (uint8_t*)heap_caps_malloc(
        kRingBufferSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    if (!ring_buffer_struct_ || !ring_buffer_storage_) {
        ESP_LOGE(TAG, "Failed to allocate PSRAM ring buffer");
        FreeRingBuffer();
        return false;
    }

    ring_buffer_ = xRingbufferCreateStatic(
        kRingBufferSize, RINGBUF_TYPE_BYTEBUF, ring_buffer_storage_, ring_buffer_struct_);
    return ring_buffer_ != nullptr;
}

void Esp32Music::FreeRingBuffer() {
    if (ring_buffer_) {
        vRingbufferDelete(ring_buffer_);
        ring_buffer_ = nullptr;
    }
    if (ring_buffer_storage_) {
        heap_caps_free(ring_buffer_storage_);
        ring_buffer_storage_ = nullptr;
    }
    if (ring_buffer_struct_) {
        heap_caps_free(ring_buffer_struct_);
        ring_buffer_struct_ = nullptr;
    }
}

bool Esp32Music::InitMp3Decoder() {
    if (mp3_decoder_) return true;
    mp3_decoder_ = MP3InitDecoder();
    return mp3_decoder_ != nullptr;
}

void Esp32Music::FreeMp3Decoder() {
    if (mp3_decoder_) {
        MP3FreeDecoder(mp3_decoder_);
        mp3_decoder_ = nullptr;
    }
}

void Esp32Music::ResetSampleRate() {
    auto codec = Board::GetInstance().GetAudioCodec();
    if (codec) {
        codec->EnableOutput(true);
    }
}

std::string Esp32Music::UrlEncode(const std::string& str) {
    std::string encoded;
    encoded.reserve(str.length() * 3);
    char hex[4];
    for (unsigned char c : str) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            encoded += static_cast<char>(c);
        } else if (c == ' ') {
            encoded += '+';
        } else {
            snprintf(hex, sizeof(hex), "%%%02X", c);
            encoded += hex;
        }
    }
    return encoded;
}

bool Esp32Music::StopStreaming() {
    abort_requested_ = true;
    is_downloading_ = false;
    is_playing_ = false;

    for (int i = 0; i < 40; ++i) {
        if (!download_task_handle_ && !play_task_handle_ && !lyric_task_handle_) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    if (ring_buffer_) {
        size_t item_size = 0;
        void* item = nullptr;
        while ((item = xRingbufferReceiveUpTo(ring_buffer_, &item_size, 0, kRingBufferSize)) != nullptr) {
            vRingbufferReturnItem(ring_buffer_, item);
        }
    }

    FreeMp3Decoder();
    InitMp3Decoder();

    if (xSemaphoreTake(lyrics_mutex_, pdMS_TO_TICKS(200)) == pdTRUE) {
        lyrics_.clear();
        lyrics_.shrink_to_fit();
        current_lyric_index_ = -1;
        xSemaphoreGive(lyrics_mutex_);
    }

    ResetSampleRate();

    auto display = Board::GetInstance().GetDisplay();
    if (display) {
        display->SetStatus("Sẵn sàng");
    }

    abort_requested_ = false;
    ESP_LOGI(TAG, "Streaming stopped. Free SRAM: %lu, Free PSRAM: %lu",
             (unsigned long)esp_get_free_internal_heap_size(),
             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

bool Esp32Music::Download(const std::string& song_name, const std::string& artist_name) {
    if (xSemaphoreTake(state_mutex_, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }

    StopStreaming();
    current_song_name_ = song_name;
    last_downloaded_data_.clear();

    std::string full_url = base_url_ + "/stream_pcm?song=" + UrlEncode(song_name) +
                           "&artist=" + UrlEncode(artist_name) +
                           "&prefer_language=vietnamese";

    auto network = Board::GetInstance().GetNetwork();
    auto http = network->CreateHttp(0);
    if (!http) {
        xSemaphoreGive(state_mutex_);
        return false;
    }

    http->SetHeader("User-Agent", "ESP32-S3-Music/2.0");
    http->SetHeader("Accept", "application/json");

    if (!http->Open("GET", full_url)) {
        ESP_LOGE(TAG, "Failed to connect to %s", full_url.c_str());
        xSemaphoreGive(state_mutex_);
        return false;
    }

    int status_code = http->GetStatusCode().value_or(-1);
    if (status_code != 200) {
        ESP_LOGE(TAG, "HTTP status error: %d", status_code);
        http->Close();
        xSemaphoreGive(state_mutex_);
        return false;
    }

    last_downloaded_data_ = http->ReadAll();
    http->Close();

    cJSON* root = cJSON_Parse(last_downloaded_data_.c_str());
    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON response");
        xSemaphoreGive(state_mutex_);
        return false;
    }

    cJSON* audio_url = cJSON_GetObjectItem(root, "audio_url");
    cJSON* lyric_url = cJSON_GetObjectItem(root, "lyric_url");

    if (!cJSON_IsString(audio_url) || strlen(audio_url->valuestring) == 0) {
        cJSON_Delete(root);
        xSemaphoreGive(state_mutex_);
        return false;
    }

    std::string audio_path = audio_url->valuestring;
    current_music_url_ = (audio_path.find("http") == 0) ? audio_path : (base_url_ + audio_path);

    if (cJSON_IsString(lyric_url) && strlen(lyric_url->valuestring) > 0) {
        std::string lrc_path = lyric_url->valuestring;
        current_lyric_url_ = (lrc_path.find("http") == 0) ? lrc_path : (base_url_ + lrc_path);
    } else {
        current_lyric_url_.clear();
    }

    cJSON_Delete(root);

    is_downloading_ = true;
    is_playing_ = true;

    xTaskCreatePinnedToCoreWithCaps(DownloadTaskWrapper, "music_dl", 8192, this, 4,
                                    &download_task_handle_, 1, MALLOC_CAP_SPIRAM);
    xTaskCreatePinnedToCoreWithCaps(PlayTaskWrapper, "music_play", 12288, this, 5,
                                    &play_task_handle_, 1, MALLOC_CAP_SPIRAM);

    if (!current_lyric_url_.empty() && display_mode_ == DISPLAY_MODE_LYRICS) {
        xTaskCreatePinnedToCoreWithCaps(LyricTaskWrapper, "music_lrc", 6144, this, 2,
                                        &lyric_task_handle_, 0, MALLOC_CAP_SPIRAM);
    }

    xSemaphoreGive(state_mutex_);
    return true;
}

std::string Esp32Music::GetDownloadResult() {
    return last_downloaded_data_;
}

void Esp32Music::DownloadTaskWrapper(void* arg) {
    auto* self = static_cast<Esp32Music*>(arg);
    self->DownloadTask();
    self->download_task_handle_ = nullptr;
    vTaskDelete(nullptr);
}

void Esp32Music::PlayTaskWrapper(void* arg) {
    auto* self = static_cast<Esp32Music*>(arg);
    self->PlayTask();
    self->play_task_handle_ = nullptr;
    vTaskDelete(nullptr);
}

void Esp32Music::LyricTaskWrapper(void* arg) {
    auto* self = static_cast<Esp32Music*>(arg);
    self->LyricTask();
    self->lyric_task_handle_ = nullptr;
    vTaskDelete(nullptr);
}

void Esp32Music::DownloadTask() {
    auto network = Board::GetInstance().GetNetwork();
    auto http = network->CreateHttp(0);
    if (!http) {
        is_downloading_ = false;
        return;
    }

    http->SetHeader("User-Agent", "ESP32-S3-Music/2.0");
    http->SetHeader("Connection", "keep-alive");

    if (!http->Open("GET", current_music_url_)) {
        ESP_LOGE(TAG, "Stream connect failed");
        is_downloading_ = false;
        return;
    }

    int status = http->GetStatusCode().value_or(-1);
    if (status != 200 && status != 206) {
        http->Close();
        is_downloading_ = false;
        return;
    }

    const size_t kChunkSize = 2048;
    uint8_t* net_buf = (uint8_t*)heap_caps_malloc(kChunkSize, MALLOC_CAP_SPIRAM);
    if (!net_buf) {
        http->Close();
        is_downloading_ = false;
        return;
    }

    while (is_downloading_ && !abort_requested_) {
        int bytes_read = http->Read(reinterpret_cast<char*>(net_buf), kChunkSize).value_or(-1);
        if (bytes_read < 0) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (bytes_read == 0) {
            ESP_LOGI(TAG, "Stream download EOF");
            break;
        }

        while (is_downloading_ && !abort_requested_) {
            if (xRingbufferSend(ring_buffer_, net_buf, bytes_read, pdMS_TO_TICKS(200)) == pdTRUE) {
                break;
            }
        }
    }

    heap_caps_free(net_buf);
    http->Close();
    is_downloading_ = false;
}

void Esp32Music::PlayTask() {
    while (is_downloading_ && !abort_requested_) {
        size_t free_space = xRingbufferGetCurFreeSize(ring_buffer_);
        size_t used_space = kRingBufferSize - free_space;
        if (used_space >= kPrebufferThreshold) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    uint8_t* mp3_buf = (uint8_t*)heap_caps_malloc(kMp3InputBufSize, MALLOC_CAP_SPIRAM);
    int16_t* pcm_buf = (int16_t*)heap_caps_malloc(kMaxPcmSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!mp3_buf || !pcm_buf) {
        if (mp3_buf) heap_caps_free(mp3_buf);
        if (pcm_buf) heap_caps_free(pcm_buf);
        is_playing_ = false;
        return;
    }

    int bytes_left = 0;
    uint8_t* read_ptr = mp3_buf;
    bool id3_checked = false;
    bool title_shown = false;
    int64_t play_time_ms = 0;

    auto& app = Application::GetInstance();
    auto codec = Board::GetInstance().GetAudioCodec();
    int target_sample_rate = codec ? codec->output_sample_rate() : 24000;
    if (target_sample_rate <= 0) target_sample_rate = 24000;

    std::vector<int16_t> resampled_pcm;

    while (is_playing_ && !abort_requested_) {
        DeviceState state = app.GetDeviceState();
        if (state == kDeviceStateListening || state == kDeviceStateSpeaking) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        if (!title_shown && !current_song_name_.empty()) {
            auto display = Board::GetInstance().GetDisplay();
            if (display) {
                std::string label = "♪ " + current_song_name_;
                display->SetStatus(label.c_str());
            }
            title_shown = true;
        }

        if (bytes_left < 4096) {
            if (bytes_left > 0 && read_ptr != mp3_buf) {
                memmove(mp3_buf, read_ptr, bytes_left);
            }
            read_ptr = mp3_buf;

            size_t space = kMp3InputBufSize - bytes_left;
            size_t received = 0;
            uint8_t* item = (uint8_t*)xRingbufferReceiveUpTo(ring_buffer_, &received, pdMS_TO_TICKS(100), space);

            if (item && received > 0) {
                memcpy(mp3_buf + bytes_left, item, received);
                bytes_left += received;
                vRingbufferReturnItem(ring_buffer_, item);

                if (!id3_checked && bytes_left >= 10) {
                    size_t skip = SkipId3Tag(read_ptr, bytes_left);
                    if (skip > 0) {
                        if (skip <= (size_t)bytes_left) {
                            read_ptr += skip;
                            bytes_left -= skip;
                        } else {
                            size_t remain_skip = skip - bytes_left;
                            bytes_left = 0;
                            while (remain_skip > 0 && !abort_requested_) {
                                size_t r = 0;
                                size_t to_read = std::min(remain_skip, kMp3InputBufSize);
                                uint8_t* dummy = (uint8_t*)xRingbufferReceiveUpTo(
                                    ring_buffer_, &r, pdMS_TO_TICKS(200), to_read);
                                if (dummy && r > 0) {
                                    remain_skip -= r;
                                    vRingbufferReturnItem(ring_buffer_, dummy);
                                } else if (!is_downloading_) {
                                    break;
                                }
                            }
                        }
                    }
                    id3_checked = true;
                }
            } else if (!is_downloading_ && bytes_left == 0) {
                break;
            }
        }

        if (bytes_left == 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        int sync_offset = MP3FindSyncWord(read_ptr, bytes_left);
        if (sync_offset < 0) {
            bytes_left = 0;
            continue;
        }
        read_ptr += sync_offset;
        bytes_left -= sync_offset;

        int err = MP3Decode(mp3_decoder_, &read_ptr, &bytes_left, pcm_buf, 0);
       /*
        if (err == 0) {
            MP3GetLastFrameInfo(mp3_decoder_, &mp3_frame_info_);
            if (mp3_frame_info_.samprate == 0 || mp3_frame_info_.nChans == 0) continue;

            int frame_ms = (mp3_frame_info_.outputSamps * 1000) /
                           (mp3_frame_info_.samprate * mp3_frame_info_.nChans);
            play_time_ms += frame_ms;
            UpdateLyricDisplay(play_time_ms + 500);

            int sample_count = mp3_frame_info_.outputSamps;
            if (mp3_frame_info_.nChans == 2) {
                sample_count /= 2;
                for (int i = 0; i < sample_count; ++i) {
                    pcm_buf[i] = (int16_t)((pcm_buf[i * 2] + pcm_buf[i * 2 + 1]) / 2);
                }
            }

            if (codec) {
                if (!codec->output_enabled()) {
                    codec->EnableOutput(true);
                }
                int src_rate = mp3_frame_info_.samprate;
                if (src_rate == target_sample_rate) {
                    std::vector<int16_t> out_vec(pcm_buf, pcm_buf + sample_count);
                    codec->OutputData(out_vec);
                } else {
                    // Resample tuyến tính chuẩn về output_sample_rate của AudioCodec
                    size_t out_samples = (size_t)((int64_t)sample_count * target_sample_rate / src_rate);
                    if (out_samples > 0) {
                        resampled_pcm.resize(out_samples);
                        for (size_t i = 0; i < out_samples; ++i) {
                            double src_pos = (double)i * (sample_count - 1) / (out_samples - 1 > 0 ? out_samples - 1 : 1);
                            size_t idx0 = (size_t)src_pos;
                            size_t idx1 = std::min(idx0 + 1, (size_t)(sample_count - 1));
                            double frac = src_pos - idx0;
                            resampled_pcm[i] = (int16_t)(pcm_buf[idx0] * (1.0 - frac) + pcm_buf[idx1] * frac);
                        }
                        codec->OutputData(resampled_pcm);
                    }
                }
            }
          

        } */
        if (err == 0) {
            MP3GetLastFrameInfo(mp3_decoder_, &mp3_frame_info_);
            if (mp3_frame_info_.samprate == 0 || mp3_frame_info_.nChans == 0) continue;

            int frame_ms = (mp3_frame_info_.outputSamps * 1000) /
                           (mp3_frame_info_.samprate * mp3_frame_info_.nChans);
            play_time_ms += frame_ms;
            UpdateLyricDisplay(play_time_ms + 500);

            int sample_count = mp3_frame_info_.outputSamps;
            if (mp3_frame_info_.nChans == 2) {
                sample_count /= 2;
                for (int i = 0; i < sample_count; ++i) {
                    pcm_buf[i] = (int16_t)((pcm_buf[i * 2] + pcm_buf[i * 2 + 1]) / 2);
                }
            }

            auto codec = Board::GetInstance().GetAudioCodec();
            if (codec) {
                if (!codec->output_enabled()) {
                    codec->EnableOutput(true);
                }
                int target_rate = codec->output_sample_rate();
                int src_rate = mp3_frame_info_.samprate;

                std::vector<int16_t> out_pcm;
                if (target_rate == src_rate || target_rate <= 0) {
                    out_pcm.assign(pcm_buf, pcm_buf + sample_count);
                } else {
                    // Nội suy tuyến tính về đúng tần số lấy mẫu của I2S phần cứng
                    size_t out_len = (size_t)((int64_t)sample_count * target_rate / src_rate);
                    out_pcm.resize(out_len);
                    for (size_t i = 0; i < out_len; ++i) {
                        double src_pos = (double)i * src_rate / target_rate;
                        size_t idx0 = (size_t)src_pos;
                        size_t idx1 = std::min(idx0 + 1, (size_t)(sample_count - 1));
                        double frac = src_pos - idx0;
                        out_pcm[i] = (int16_t)(pcm_buf[idx0] * (1.0 - frac) + pcm_buf[idx1] * frac);
                    }
                }
                codec->OutputData(out_pcm);
            }
        }
        else {
            if (bytes_left > 1) {
                read_ptr++;
                bytes_left--;
            } else {
                bytes_left = 0;
            }
        }
    }

    heap_caps_free(mp3_buf);
    heap_caps_free(pcm_buf);
    is_playing_ = false;
}

size_t Esp32Music::SkipId3Tag(const uint8_t* data, size_t size) {
    if (!data || size < 10 || memcmp(data, "ID3", 3) != 0) return 0;
    uint32_t tag_size = ((uint32_t)(data[6] & 0x7F) << 21) |
                        ((uint32_t)(data[7] & 0x7F) << 14) |
                        ((uint32_t)(data[8] & 0x7F) << 7)  |
                        ((uint32_t)(data[9] & 0x7F));
    return 10 + tag_size;
}

void Esp32Music::LyricTask() {
    FetchAndParseLyrics(current_lyric_url_);
}

bool Esp32Music::FetchAndParseLyrics(const std::string& lyric_url) {
    auto network = Board::GetInstance().GetNetwork();
    auto http = network->CreateHttp(0);
    if (!http || !http->Open("GET", lyric_url)) return false;

    if (http->GetStatusCode().value_or(-1) != 200) {
        http->Close();
        return false;
    }

    std::string content = http->ReadAll();
    http->Close();

    std::vector<LyricLine> parsed;
    size_t pos = 0;
    while (pos < content.size()) {
        size_t end = content.find('\n', pos);
        if (end == std::string::npos) end = content.size();
        std::string line = content.substr(pos, end - pos);
        pos = end + 1;

        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 8 && line[0] == '[') {
            size_t close = line.find(']');
            size_t colon = line.find(':');
            if (close != std::string::npos && colon != std::string::npos && colon < close) {
                int min = atoi(line.substr(1, colon - 1).c_str());
                float sec = strtof(line.substr(colon + 1, close - colon - 1).c_str(), nullptr);
                int64_t ts = (int64_t)(min * 60000 + sec * 1000);
                std::string txt = line.substr(close + 1);
                if (!txt.empty()) {
                    parsed.push_back({ts, std::move(txt)});
                }
            }
        }
    }

    std::sort(parsed.begin(), parsed.end(), [](const LyricLine& a, const LyricLine& b) {
        return a.timestamp_ms < b.timestamp_ms;
    });

    if (xSemaphoreTake(lyrics_mutex_, pdMS_TO_TICKS(500)) == pdTRUE) {
        lyrics_ = std::move(parsed);
        current_lyric_index_ = -1;
        xSemaphoreGive(lyrics_mutex_);
    }
    return true;
}

void Esp32Music::UpdateLyricDisplay(int64_t current_time_ms) {
    if (xSemaphoreTake(lyrics_mutex_, 0) != pdTRUE) return;

    if (lyrics_.empty()) {
        xSemaphoreGive(lyrics_mutex_);
        return;
    }

    int new_idx = current_lyric_index_;
    for (int i = std::max(0, new_idx); i < (int)lyrics_.size(); ++i) {
        if (lyrics_[i].timestamp_ms <= current_time_ms) {
            new_idx = i;
        } else {
            break;
        }
    }

    if (new_idx != current_lyric_index_ && new_idx >= 0) {
        current_lyric_index_ = new_idx;
        auto display = Board::GetInstance().GetDisplay();
        if (display) {
            display->SetChatMessage("assistant", lyrics_[new_idx].text.c_str());
        }
    }

    xSemaphoreGive(lyrics_mutex_);
}

void Esp32Music::SetDisplayMode(DisplayMode mode) {
    display_mode_ = mode;
}