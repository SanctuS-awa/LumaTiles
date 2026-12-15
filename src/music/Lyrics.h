#pragma once
#include "Model.h"
#include <filesystem>
#include <string_view>

namespace luma {
// Word times are absolute. Untimed LRC lines have an empty words vector.
Lines parseLyrics(std::wstring_view content, std::wstring_view title={},int64_t* durationMs=nullptr);
namespace lyric_detail {
// Pure metadata checks shared with the offline tests.
bool sameTitle(std::wstring_view a,std::wstring_view b);
bool matchesArtist(std::wstring_view credit,std::wstring_view artist);
int64_t matchSearch(const Track&,std::wstring_view json,int64_t* durationMs=nullptr);
}
class Lyrics {
public:
    Lyrics();
    ~Lyrics();
    Lyrics(const Lyrics&) = delete;
    Lyrics& operator=(const Lyrics&) = delete;
    void request(const Track&, bool allowOnline, const std::filesystem::path& localFile = {},
                 const std::filesystem::path& lyricsFolder = {});
    bool pending();
    // Explicit track length from the matched catalog entry or lyric file.
    // Zero means unknown. The end of the last cue is not a track length.
    int64_t durationMs();
    std::shared_ptr<const Lines> snapshot();
    std::wstring status();
private:
    struct Worker;
    std::shared_ptr<Worker> worker;
};
}
