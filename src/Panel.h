#pragma once
#include "Settings.h"
#include <windows.h>
#include <memory>
#include <string>

namespace luma {

// The panel is a separate tool window. The supplied owner only receives messages.
class Panel {
public:
    Panel();
    ~Panel();
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;

    bool create(HWND owner, Settings& settings, UINT changeMessage);
    HWND hwnd() const;
    void sync();
    void status(const std::wstring&);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
