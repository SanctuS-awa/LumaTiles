#pragma once
#include "PersonalModel.h"
#include <thread>

namespace widgets {
struct Card;
struct App;
constexpr UINT photoReady=WM_APP+36;
constexpr UINT_PTR photoTimer=36;
enum PersonalAction : int {
    NoteOpen=1200, NoteSave, NoteCancel,
    PhotoBrowse, PhotoBack, PhotoNext,
    ShelfAdd, ShelfBack, ShelfNext,
    ShelfFile=1220, ShelfRemove=1230
};
struct PersonalController {
    personal::Shelf shelf;
    std::wstring note,folder;
    bool dirtyNote=false;
    std::jthread decoder;
    personal::Album decoded;
    int queued=0;
    void load(App& app);
    void saveNote(App& app);
    void syncShelf(App& app);
    void syncPhotos(App& app);
    void request(App& app,int step,bool automatic=false);
    void finish(App& app);
    void stop(App& app);
};
void setupPersonal(Card& card);
void releasePersonal(Card& card);
void personalAction(Card& card,int action);
void personalScroll(Card& card,int amount);
void dragShelfItem(Card& card,int action);
bool photoTransition(Card& card);
} // widgets
