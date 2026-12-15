#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

// Exercise the real wallpaper source through a private LumaTiles instance. Never
// replace the desktop wallpaper, drive its host, or synthesize image content.
namespace {
namespace fs = std::filesystem;
constexpr int automatic = 40, powerSaving = 41, still = 42;
constexpr int skipped = 77;
std::ofstream report;

void logLine(const std::string& line) {
    std::cout << line << std::endl;
    if (report.is_open()) report << line << std::endl;
}
void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
struct Sample {
    ULONGLONG timeMs, cpu100ns;
    ULONG_PTR samples, uploads;
};

struct Child {
    HANDLE process;
    DWORD pid;
    HWND dock{}, settings{};
    Child(const fs::path& exe, const fs::path& dir) {
        std::wstring args = L"\"" + exe.wstring() + L"\" \"--data-dir=" + dir.wstring() +
                            L"\" --stats --test --defer-weather --settings";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        check(CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr,
                             exe.parent_path().c_str(), &si, &pi) != FALSE, "launch Dock");
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        pid = pi.dwProcessId;
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    bool owns(HWND w) const {
        DWORD id{};
        return w && GetWindowThreadProcessId(w, &id) && id == pid &&
               WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }
    HWND window(PCWSTR cls) const {
        HWND w{};
        while ((w = FindWindowExW(nullptr, w, cls, nullptr))) if (owns(w)) return w;
        return nullptr;
    }
    void wait(DWORD ms) const {
        check(WaitForSingleObject(process, ms) == WAIT_TIMEOUT, "unexpected child exit");
    }
    bool until(DWORD ms, auto predicate) const {
        const auto deadline = GetTickCount64() + ms;
        do {
            if (predicate()) return true;
            wait(40);
        } while (GetTickCount64() < deadline);
        return false;
    }
    bool close() const {
        HWND w = window(L"LumaDock.Window");
        DWORD status{};
        return w && PostMessageW(w, WM_CLOSE, 0, 0) && WaitForSingleObject(process, 8000) == WAIT_OBJECT_0 &&
               GetExitCodeProcess(process, &status) && !status;
    }
    ~Child() {
        if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) close();
        CloseHandle(process);
    }
    void ready() {
        check(until(20000, [&] {
            dock = window(L"LumaDock.Window");
            settings = window(L"LumaTiles.Settings");
            return dock && settings && IsWindowVisible(settings) && owns(GetDlgItem(settings, still));
        }), "test windows not ready");
        if (!IsIconic(settings)) ShowWindowAsync(settings, SW_MINIMIZE);
        check(until(3000, [&] { return IsIconic(settings); }), "minimize test settings");
    }
    void mode(int id, bool click = true) const {
        check(owns(settings), "missing test panel");
        HWND button = GetDlgItem(settings, id);
        check(owns(button) && IsWindowEnabled(button), "mode control not available");
        DWORD_PTR result{};
        auto send = [&](UINT msg) {
            check(owns(button) && SendMessageTimeoutW(button, msg, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                                     4000, &result), "setting mode");
        };
        if (click) send(BM_CLICK);
        send(BM_GETCHECK);
        check(result == BST_CHECKED, "mode not selected");
    }
    Sample sample() const {
        check(owns(dock), "missing test Dock");
        FILETIME created{}, finished{}, kernel{}, user{};
        check(GetProcessTimes(process, &created, &finished, &kernel, &user) != FALSE, "process times");
        auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        // SetProp values start at zero, represented by a missing property.
        return {GetTickCount64(), ticks(kernel) + ticks(user),
                ULONG_PTR(GetPropW(dock, L"MotionSamples")), ULONG_PTR(GetPropW(dock, L"MotionUploads"))};
    }
};

void interval(const char* name, Sample a, Sample b) {
    check(b.timeMs > a.timeMs && b.samples >= a.samples && b.uploads >= a.uploads, "counter reset");
    const double elapsed = double(b.timeMs - a.timeMs);
    const double cpu = double(b.cpu100ns - a.cpu100ns) / 10000;
    const DWORD cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    check(cpus != 0, "processor count");
    std::ostringstream out;
    out << std::fixed << std::setprecision(3) << name << " elapsed_ms=" << elapsed
        << " samples=" << b.samples - a.samples << " uploads=" << b.uploads - a.uploads
        << " cpu_ms=" << cpu << " cpu_percent_normalized=" << 100 * cpu / (elapsed * cpus);
    logLine(out.str());
}

int run(const fs::path& exe, const fs::path& dir) {
    Child app(exe, dir);
    app.ready();
    app.mode(automatic, false);
    logLine("Launched private Dock PID " + std::to_string(app.pid));
    if (!app.until(12000, [&] { return app.sample().samples >= 2; })) {
        // Only skip if the real Dock itself confirmed there was no usable layer.
        std::ifstream first(dir / L"first.txt");
        bool matched = false, noLayer = false;
        for (std::string line; std::getline(first, line);) {
            matched |= line == "pid=" + std::to_string(app.pid);
            noLayer |= line == "wallpaper_layer=0";
        }
        check(matched && noLayer, "no completed sample pair, check wallpaper layer and visibility");
        check(app.close(), "normal shutdown");
        logLine("SKIP no eligible Wallpaper Engine layer reported by this Dock");
        return skipped;
    }
    const auto autoStart = app.sample();
    app.wait(5000);
    const auto autoEnd = app.sample();
    interval("automatic", autoStart, autoEnd);
    check(autoEnd.samples > autoStart.samples, "automatic mode stopped sampling");
    check(autoEnd.uploads > autoStart.uploads, "no changing frames uploaded, check for a paused or still source");

    app.mode(powerSaving);
    app.wait(800);
    const auto lowStart = app.sample();
    app.wait(4000);
    interval("power_saving", lowStart, app.sample());

    app.mode(still);
    app.wait(800); // Let any in-flight frame finish before measuring the pause.
    const auto pauseStart = app.sample();
    app.wait(4000);
    const auto pauseEnd = app.sample();
    interval("static", pauseStart, pauseEnd);
    check(pauseStart.samples == pauseEnd.samples && pauseStart.uploads == pauseEnd.uploads,
          "static mode continued sampling or uploading");

    app.mode(automatic);
    const bool resumed = app.until(10000, [&] {
        const auto now = app.sample();
        return now.samples >= pauseEnd.samples + 2 && now.uploads > pauseEnd.uploads;
    });
    interval("automatic_resumed", pauseEnd, app.sample());
    check(resumed, "automatic sampling and changed-frame uploads did not resume");
    check(app.close(), "normal shutdown");
    logLine("PASS real wallpaper updates, static pause, automatic resume");
    return 0;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 3, "usage: motion_probe.exe path/to/LumaTiles.exe new-directory");
        const auto exe = fs::absolute(argv[1]).lexically_normal();
        auto dir = fs::absolute(argv[2]).lexically_normal();
        if (dir.filename().empty()) dir = dir.parent_path();
        check(fs::is_regular_file(exe), "missing executable");
        check(fs::create_directories(dir), "refusing to reuse an existing test directory");
        report.open(dir / L"motion-probe.log");
        check(report.good(), "cannot open probe log");
        return run(exe, dir);
    } catch (const std::exception& e) {
        logLine(std::string("FAIL ") + e.what());
        return 1;
    }
}
