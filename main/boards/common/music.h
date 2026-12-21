#pragma once

#include <string>

class Music {
public:
    virtual ~Music() = default;
    virtual bool Download(const std::string& song_name, const std::string& artist_name = "") = 0;
    virtual std::string GetDownloadResult() = 0;
    virtual bool StopStreaming() = 0;
};
