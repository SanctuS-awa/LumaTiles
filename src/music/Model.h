#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace luma {
using Bytes = std::vector<uint8_t>;
struct Track {
    std::wstring source, title, artist, album;
    bool connected=false, playing=false, netease=false, estimated=false, buffering=false;
    bool canToggle=false, canPrev=false, canNext=false;
    bool canSeek=false;
    int64_t positionMs=0, durationMs=0;
    std::shared_ptr<const Bytes> cover;
    bool demo=false;
    std::array<float,5> levels{};
    bool sameSong(const Track& b) const {
        return source==b.source && title==b.title && artist==b.artist && album==b.album && demo==b.demo;
    }
};
struct Word {
    int64_t startMs=0, endMs=0;
    std::wstring text;
};
struct Line {
    int64_t startMs=0, endMs=0;
    std::wstring text;
    std::vector<Word> words;
};
using Lines = std::vector<Line>;
struct State {
    Track track;
    std::shared_ptr<const Lines> lyrics;
    int current=-1;
    uint32_t accent=0xABCFEF, secondary=0xEFB79D; // 0xRRGGBB
};
}
