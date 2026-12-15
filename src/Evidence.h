#pragma once
#include "Presentation.h"
#include <filesystem>
#include <fstream>
#include <chrono>
namespace luma {
void savePng(const std::filesystem::path& name,const std::vector<uint32_t>& pixels,unsigned width,unsigned height);
void runEvidence(Renderer&,HWND window,const std::filesystem::path& directory,bool bench,bool holdout,bool trace);
class Recorder {
    std::ofstream raw,timeline;
    unsigned width{},height{};
    std::chrono::steady_clock::time_point start{};
public:
    void startAt(const std::filesystem::path& path);
    explicit operator bool() const { return raw.is_open(); }
    void frame(Renderer&,const Frame&);
    void stop();
};
}
