#include <windows.h>
#include "DockShell.h"
#include <psapi.h>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
using Count = unsigned long long;
std::ofstream report;
bool baseline=false,metadata=false;

void check(bool condition, const char* why) {
    if (!condition) throw std::runtime_error(why);
}
void logLine(const std::string& text) {
    std::cout << text << std::endl;
    if (report.is_open()) report << text << std::endl;
}

struct Child {
    HANDLE process;
    DWORD pid;
    Child(const fs::path& exe, const fs::path& dir) {
        std::wstring args = L"\"" + exe.wstring() + L"\" \"--data-dir=" +
                            dir.wstring() + L"\" --stats --test --defer-weather";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        check(CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, FALSE, 0,
                             nullptr, exe.parent_path().c_str(), &si, &pi) != FALSE, "launch Dock");
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        pid = pi.dwProcessId;
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    HWND window() const {
        HWND w{};
        while ((w = FindWindowExW(nullptr, w, L"LumaDock.Window", nullptr))) {
            DWORD id{};
            if (GetWindowThreadProcessId(w, &id) && id == pid &&
                WaitForSingleObject(process, 0) == WAIT_TIMEOUT) return w;
        }
        return nullptr;
    }
    void pause(DWORD ms) const {
        check(WaitForSingleObject(process, ms) == WAIT_TIMEOUT, "unexpected child exit");
    }
    bool close() const {
        HWND w = window();
        DWORD status{};
        return w && PostMessageW(w, WM_CLOSE, 0, 0) && WaitForSingleObject(process, 8000) == WAIT_OBJECT_0 &&
               GetExitCodeProcess(process, &status) && !status;
    }
    ~Child() {
        if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) close();
        CloseHandle(process);
    }
};

struct Stats { Count reads, frames, ticks; };
Stats readStats(const Child& child, const fs::path& file, bool exited = false) {
    const auto deadline = GetTickCount64() + 20000;
    do {
        std::ifstream stream(file);
        std::map<std::string, Count> fields;
        std::string line;
        while (std::getline(stream, line)) {
            const auto pos = line.find('=');
            if (pos == line.npos || stream.eof()) continue; // Never use a partial line.
            Count n{};
            const auto end = line.data() + line.size();
            const auto parsed = std::from_chars(line.data() + pos + 1, end, n);
            if (parsed.ec == std::errc{} && parsed.ptr == end) fields[line.substr(0, pos)] = n;
        }
        const auto counter=baseline?"wallpaper_uploads":"wallpaper_reads";
        if (fields.contains(counter) && fields.contains("ticks") && fields.contains("frames")) {
            check(fields.at("pid") == child.pid, "stats PID mismatch");
            logLine(file.filename().string() + " pid=" + std::to_string(child.pid) +
                    " "+counter+"=" + std::to_string(fields.at(counter)) +
                    " frames=" + std::to_string(fields.at("frames")));
            return {fields.at(counter), fields.at("frames"), fields.at("ticks")};
        }
        if (exited) break;
        child.pause(30);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error("missing or incomplete stats: " + file.filename().string());
}

struct Sample { Count timeMs, cpu100ns; };
Sample sample(const Child& child, const char* stage) {
    FILETIME created{}, finished{}, kernel{}, user{};
    check(GetProcessTimes(child.process, &created, &finished, &kernel, &user) != FALSE, "process times");
    auto ticks = [](FILETIME t) { return (Count(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    Sample data{GetTickCount64(), ticks(kernel) + ticks(user)};
    PROCESS_MEMORY_COUNTERS_EX mem{};
    mem.cb = sizeof mem;
    check(GetProcessMemoryInfo(child.process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),
                               sizeof mem) != FALSE, "process memory");
    std::ostringstream out;
    out << std::fixed << std::setprecision(2) << stage
        << " working_set_MiB=" << double(mem.WorkingSetSize) / 1048576
        << " private_MiB=" << double(mem.PrivateUsage) / 1048576;
    logLine(out.str());
    return data;
}
void interval(const char* stage, Sample a, Sample b, Stats start, Stats end) {
    check(end.frames >= start.frames && end.ticks > start.ticks && b.timeMs > a.timeMs, "counter reset");
    double cpuMs = double(b.cpu100ns - a.cpu100ns) / 10000;
    double elapsed = double(b.timeMs - a.timeMs);
    DWORD cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    check(cpus != 0, "logical processor count");
    std::ostringstream out;
    out << std::fixed << std::setprecision(3) << stage << " elapsed_ms=" << elapsed
        << " cpu_ms=" << cpuMs << " cpu_percent_normalized=" << 100 * cpuMs / (elapsed * cpus)
        << " dock_frames_delta=" << end.frames - start.frames;
    logLine(out.str());
}

void run(const fs::path& exe, const fs::path& dir) {
    // This probe counts explicit snapshot reads. Automatic frame delivery
    // has independent counters and is exercised by motion_probe.
    if(!baseline){
        dock::Config config;
        config.wallpaperMode=2;
        check(dock::save(dir.wstring(),config),"select static mode");
    }
    // Only the test process and its child see the temporary APPDATA. Neither
    // the wallpaper nor the real shell's profile or preferences are changed.
    const auto shadow=dir/L"Microsoft"/L"Windows"/L"Themes";
    if(metadata){
        check(fs::create_directories(shadow),"prepare metadata directory");
        check(SetEnvironmentVariableW(L"APPDATA",dir.c_str())!=FALSE,"child environment");
    }
    Child app(exe, dir);
    const auto first = readStats(app, dir / L"first.txt");
    const auto a = sample(app, "before");
    // Only simulate receipt by this test Dock. No wallpaper API call or broadcast.
    // Space the burst across render ticks so draw batching cannot mask repeated reads.
    if(metadata){
        check((std::ofstream(shadow/L"TranscodedWallpaper")<<"metadata only").good(),"create metadata marker");
    }else for (int i = 0; i < 40; ++i) {
        HWND w = app.window();
        DWORD_PTR result{};
        check(w && SendMessageTimeoutW(w, WM_SETTINGCHANGE, SPI_SETDESKWALLPAPER, 0,
                                       SMTO_BLOCK | SMTO_ABORTIFHUNG, 2000, &result),
              "test Dock notification");
        app.pause(15);
    }
    check(!fs::exists(dir / L"stable.txt"), "notification burst exceeded sample window");
    const auto stable = readStats(app, dir / L"stable.txt");
    const auto b = sample(app, "stable");
    app.pause(2000);
    const auto c = sample(app, "before_close");
    check(app.close(), "normal shutdown");
    const auto end = readStats(app, dir / L"end.txt", true);
    interval("burst_and_settle", a, b, first, stable);
    interval("idle", b, c, stable, end);
    if(baseline){logLine("Baseline upload delta="+std::to_string(stable.reads-first.reads));return;}
    check(stable.reads == first.reads + 1, "expected exactly one additional wallpaper read");
    check(end.reads == stable.reads, "wallpaper kept reloading after settling");
    if(metadata)logLine("PASS one new wallpaper read after isolated metadata-only change, no broadcast, no continuing reads");
    else logLine("PASS 40 targeted notifications, one new wallpaper read, no continuing reads");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        baseline=argc==4 && std::wstring(argv[3])==L"--baseline";
        metadata=argc==4 && std::wstring(argv[3])==L"--metadata";
        check(argc == 3 || baseline || metadata, "usage: wallpaper_refresh_probe.exe path/to/LumaTiles.exe new-directory [--baseline|--metadata]");
        const auto exe = fs::absolute(argv[1]).lexically_normal();
        auto dir = fs::absolute(argv[2]).lexically_normal();
        if (dir.filename().empty()) dir = dir.parent_path();
        check(fs::is_regular_file(exe), "missing executable");
        check(fs::create_directories(dir), "refusing to reuse an existing test directory");
        report.open(dir / L"wallpaper-refresh.log");
        check(report.good(), "cannot open probe log");
        run(exe, dir);
        return 0;
    } catch (const std::exception& e) {
        logLine(std::string("FAIL ") + e.what());
        return 1;
    }
}
