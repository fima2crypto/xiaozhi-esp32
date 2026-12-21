#pragma once

#include "music.h"
#include "mp3dec.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/ringbuf.h>

#include <string>
#include <vector>
#include <atomic>

class Esp32Music : public Music {
public:
    enum DisplayMode {
        DISPLAY_MODE_SPECTRUM = 0,
        DISPLAY_MODE_LYRICS = 1
    };

    Esp32Music();
    ~Esp32Music() override;

    bool Download(const std::string& song_name, const std::string& artist_name = "") override;
    std::string GetDownloadResult() override;
    bool StopStreaming() override;
    void SetDisplayMode(DisplayMode mode);

private:
    struct LyricLine {
        int64_t timestamp_ms;
        std::string text;
    };

    // Cấu hình bộ đệm trên PSRAM (512KB RingBuffer, nạp trước 64KB cho bitrate cao 320kbps)
    static constexpr size_t kRingBufferSize = 512 * 1024;
    static constexpr size_t kPrebufferThreshold = 8 * 1024;
    static constexpr size_t kMp3InputBufSize = 8192;
    static constexpr size_t kMaxPcmSamples = 2304; // Tối đa 1152 mẫu * 2 kênh stereo

    // Đổi địa chỉ IP này thành IP máy chạy music_server.py của bạn
    std::string base_url_ = "http://192.168.1.189:5005";
    std::string last_downloaded_data_;
    std::string current_music_url_;
    std::string current_lyric_url_;
    std::string current_song_name_;

    std::atomic<DisplayMode> display_mode_{DISPLAY_MODE_LYRICS};
    std::atomic<bool> is_downloading_{false};
    std::atomic<bool> is_playing_{false};
    std::atomic<bool> abort_requested_{false};

    TaskHandle_t download_task_handle_ = nullptr;
    TaskHandle_t play_task_handle_ = nullptr;
    TaskHandle_t lyric_task_handle_ = nullptr;

    RingbufHandle_t ring_buffer_ = nullptr;
    StaticRingbuffer_t* ring_buffer_struct_ = nullptr;
    uint8_t* ring_buffer_storage_ = nullptr;

    SemaphoreHandle_t state_mutex_ = nullptr;
    SemaphoreHandle_t lyrics_mutex_ = nullptr;

    std::vector<LyricLine> lyrics_;
    int current_lyric_index_ = -1;

    HMP3Decoder mp3_decoder_ = nullptr;
    MP3FrameInfo mp3_frame_info_{};

    bool InitRingBuffer();
    void FreeRingBuffer();
    bool InitMp3Decoder();
    void FreeMp3Decoder();
    void ResetSampleRate();

    static void DownloadTaskWrapper(void* arg);
    static void PlayTaskWrapper(void* arg);
    static void LyricTaskWrapper(void* arg);

    void DownloadTask();
    void PlayTask();
    void LyricTask();

    bool FetchAndParseLyrics(const std::string& lyric_url);
    void UpdateLyricDisplay(int64_t current_time_ms);
    size_t SkipId3Tag(const uint8_t* data, size_t size);
    std::string UrlEncode(const std::string& str);
};
