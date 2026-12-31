#ifndef MUSIC_SERVICE_H_
#define MUSIC_SERVICE_H_

#include <string>

#include "music_types.h"

// Music API configuration
#define MUSIC_API_URL "http://192.168.1.189:8000/search"
#define MUSIC_API_KEY "doi-khoa-nay"

bool SearchMusic(const std::string& query, MusicTrack& track);

#endif  // MUSIC_SERVICE_H_