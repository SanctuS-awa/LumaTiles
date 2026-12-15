#pragma once
#include "Model.h"
#include <array>
#include <filesystem>
#include <utility>

namespace luma {
struct Correction {
    int offset = 0;
    std::filesystem::path file;
};

// Main-thread store. Only explicit edits change records or their eviction order.
class Corrections {
public:
    void open(const std::filesystem::path& folder);
    Correction get(const Track&);
    bool set(const Track&, const Correction&);
private:
    std::filesystem::path path;
    std::vector<std::pair<std::array<uint8_t,32>, Correction>> records;
};
}
