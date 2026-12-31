#ifndef MUSIC_SERVICE_H_
#define MUSIC_SERVICE_H_

#include <string>

#include "music_types.h"

bool SearchMusic(const std::string& query, MusicTrack& track);

#endif  // MUSIC_SERVICE_H_