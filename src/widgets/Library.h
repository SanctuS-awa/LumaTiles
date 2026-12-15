#pragma once
#include "Widgets.h"
#include <memory>

namespace widgets {
struct App;

// Embedded settings content. The desktop host owns cards and all mutations.
class Library final {
public:
    HWND hwnd{};
    std::wstring profileDraft;
    bool finishProfile();
    Library();
    ~Library();
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;
    void open(App& app,HWND parent,RECT bounds,int effectiveDpi,bool profiles);
    void close();
    void refresh();
    void message(const std::wstring& text);
private:
    struct Panel;
    std::unique_ptr<Panel> panel;
};
} // namespace widgets
