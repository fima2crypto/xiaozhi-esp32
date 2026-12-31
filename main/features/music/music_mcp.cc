#include "music_mcp.h"

#include "music_manager.h"
#include "mcp_server.h"

void RegisterMusicMcpTools() {
    McpServer::GetInstance().AddTool(
        "self.music.play",
        "Play a song when the user asks for music. `query` is the song title and/or artist, "
        "keep Vietnamese diacritics. Playback starts after you finish a very short reply.",
        PropertyList({Property("query", kPropertyTypeString)}),
        [](const PropertyList& properties) -> ReturnValue {
            const auto query = properties["query"].value<std::string>();
            return PlayMusicAsync(query);
        });
}
