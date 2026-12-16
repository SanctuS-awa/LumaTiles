#include "App.h"
#include "../DockShell.h"
#include "../GlassVisibility.h"
#include <shlobj.h>
#include <wrl/client.h>

namespace widgets {
using Microsoft::WRL::ComPtr;
namespace {
using Paths=std::vector<std::wstring>;
constexpr UINT slideInterval=30000;

struct Modal {
    App& app;
    HWND owner;
    HWND previous=GetForegroundWindow();
    Modal(App& a,HWND w):app(a),owner(w){a.modal=true;}
    ~Modal(){
        app.modal=false;
        if(previous&&previous!=owner&&GetForegroundWindow()==owner&&IsWindow(previous))
            SetForegroundWindow(previous);
    }
};
Paths choose(App& app,HWND owner,bool folder){
    Modal modal(app,owner);
    ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    const DWORD flags=FOS_DONTADDTORECENT|FOS_NOCHANGEDIR|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|
        (folder?FOS_PICKFOLDERS:FOS_FILEMUSTEXIST|FOS_NODEREFERENCELINKS|FOS_ALLOWMULTISELECT);
    if(FAILED(dialog->SetOptions(flags)))return {};
    dialog->SetTitle(folder?L"选择本地照片文件夹":L"添加文件到暂存架");
    dialog->SetOkButtonLabel(folder?L"选择文件夹":L"暂存");
    ComPtr<IShellItemArray> selection;
    DWORD count=0;
    SetForegroundWindow(owner);
    if(FAILED(dialog->Show(owner))||FAILED(dialog->GetResults(&selection))||
       FAILED(selection->GetCount(&count)))return {};
    Paths files;
    for(DWORD i=0;i<std::min<DWORD>(count,personal::shelfLimit+1);++i){
        ComPtr<IShellItem> item;
        PWSTR name{};
        if(SUCCEEDED(selection->GetItemAt(i,&item))&&SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&name))){
            files.emplace_back(name);
            CoTaskMemFree(name);
        }
    }
    return files;
}

Card* photoCard(App& a){
    for(auto& c:a.cards)if(c.view.kind==Kind::Photos)return &c;
    return nullptr;
}
bool active(const Card& card){
    const auto& a=*card.app;
    return a.awake&&!a.locked&&!a.state.desktopHidden&&a.state.slot(card.index).visible&&
           card.monitor!=a.fullscreen&&IsWindowVisible(card.hwnd)&&!IsIconic(card.hwnd);
}
bool exposed(const Card& card){
    return card.app->test||card.app->raised||dock::visibleGlass({&card.hwnd,1})!=0;
}
void setFolder(App& a,const std::wstring& path){
    if(!personal::storeText(a.folder/personal::albumFile,personal::pathLimit,path)){
        a.warn(L"照片文件夹未保存，请检查本地存储空间和权限。");return;
    }
    auto& p=a.personal;
    p.folder=path;
    p.queued=0;
    if(p.decoder.joinable())p.decoder.request_stop();
    if(auto c=photoCard(a)){
        c->view.personal={};
        c->view.hovered=None;c->dirty=true;
        KillTimer(c->hwnd,photoTimer);
    }
    p.syncPhotos(a);
    a.notifyPreferences();
}

void updateShelf(Card& c){
    auto& view=c.view.personal;
    const auto& items=c.app->personal.shelf.files;
    view.total=int(items.size());
    view.start=std::clamp(view.start,0,std::max(0,view.total-personal::rows));
    view.names={};
    for(int row=0;row<personal::rows&&view.start+row<view.total;++row)
        view.names[row]=fs::path(items[view.start+row]).filename().wstring();
    c.view.hovered=None;
    c.dirty=true;
    if(c.app->test)SetPropW(c.hwnd,L"ShelfCount",HANDLE(INT_PTR(view.total)));
}
void addItems(Card& card,Paths paths){
    auto& a=*card.app;
    if(paths.empty()||a.modal||a.editing||!active(card))return;
    const int inserted=a.personal.shelf.add(paths);
    if(inserted){
        card.view.personal.start=0;
        card.view.personal.stale=-1;
        a.personal.syncShelf(a);
    }
    if(inserted<int(paths.size()))a.warn(a.shelfCount()==personal::shelfLimit?
        L"暂存架已满，最多暂存 32 个文件。":L"已略过重复、不可用或非本地的文件。");
}

class Source final : public IDropSource {
    ULONG refs=1;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** result)override{
        if(!result)return E_POINTER;
        *result=nullptr;
        if(id!=IID_IUnknown&&id!=IID_IDropSource)return E_NOINTERFACE;
        *result=static_cast<IDropSource*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{
        const ULONG n=--refs;
        if(!n)delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL cancel,DWORD keys)override{
        if(cancel||(keys&MK_RBUTTON))return DRAGDROP_S_CANCEL;
        return (keys&MK_LBUTTON)?S_OK:DRAGDROP_S_DROP;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD)override{return DRAGDROP_S_USEDEFAULTCURSORS;}
};
}

void PersonalController::load(App& app){
    personal::readText(app.folder/personal::noteFile,personal::noteLimit,note);
    if(!personal::readText(app.folder/personal::albumFile,personal::pathLimit,folder)||
       (!folder.empty()&&!personal::localPath(folder)))folder.clear();
}
void PersonalController::stop(App& app){
    queued=0;
    if(decoder.joinable()){
        decoder.request_stop();
        decoder.join();
    }
    decoded={};
    if(dirtyNote)saveNote(app);
}
void PersonalController::saveNote(App& app){
    dirtyNote=!personal::storeText(app.folder/personal::noteFile,personal::noteLimit,note);
    if(dirtyNote&&app.warn)app.warn(L"便签暂时仅保存在内存中。请检查本地存储空间和权限。");
}
void App::clearShelf(){
    if(!awake||locked||modal)return;
    personal.shelf.files.clear();
    personal.syncShelf(*this);
}
void PersonalController::syncShelf(App& app){
    for(auto& c:app.cards)if(c.view.kind==Kind::Shelf)updateShelf(c);
    app.notifyPreferences();
}

void dragShelfItem(Card& c,int action){
    const int index=c.view.personal.start+action-ShelfFile;
    auto& a=*c.app;
    c.closeGesture(false);
    if(index<0||index>=a.shelfCount()||a.modal||a.editing||!active(c))return;
    ComPtr<IDataObject> data;
    if(FAILED(personal::copyObject(a.personal.shelf.files[index],&data))){
        c.view.personal.stale=index;
        a.warn(L"文件可能已移动，暂时无法拖出。可以移除引用后重新添加。");
        return;
    }
    c.view.personal.stale=-1;
    Modal modal(a,c.hwnd);
    ComPtr<IDropSource> source;
    source.Attach(new Source());
    DWORD effect=0;
    // Never honor MOVE, LINK, or a performed effect as a request to delete.
    DoDragDrop(data.Get(),source.Get(),DROPEFFECT_COPY,&effect);
    c.over=false;c.view.hovered=None;c.dirty=true;
}

void App::choosePhotoFolder(HWND owner){
    if(!awake||locked||modal||!IsWindow(owner))return;
    const auto files=choose(*this,owner,true);
    if(files.empty())return;
    const auto& path=files.front();
    if(!personal::localPath(path)||(GetFileAttributesW(path.c_str())&
       (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE))){
        warn(L"请选择本机上已下载、可直接读取的照片文件夹。");return;
    }
    setFolder(*this,path);
}
void App::clearPhotoFolder(){if(awake&&!locked&&!modal)setFolder(*this,L"");}

void PersonalController::syncPhotos(App& app){
    auto c=photoCard(app);
    if(!c||!active(*c)||folder.empty()){
        queued=0;
        if(decoder.joinable())decoder.request_stop();
        if(c){
            KillTimer(c->hwnd,photoTimer);
            c->view.personal.previous.reset();
            if(auto& image=c->view.personal.photo)image->texture.reset();
            c->view.personal.fade=1;
            if(!c->view.personal.photo)c->view.personal.status.clear();
        }
        return;
    }
    auto& v=c->view.personal;
    if(!v.photo&&v.status.empty())request(app,1);
    else if(v.photo&&v.total>1&&!decoder.joinable())SetTimer(c->hwnd,photoTimer,slideInterval,nullptr);
}
void PersonalController::request(App& app,int step,bool automatic){
    Card* c=photoCard(app);
    if(!c||folder.empty())return;
    KillTimer(c->hwnd,photoTimer);
    if(!active(*c))return;
    if(automatic&&(app.modal||app.editing||c->over||c->held||!exposed(*c))){
        SetTimer(c->hwnd,photoTimer,slideInterval,nullptr);return;
    }
    if(decoder.joinable()){queued=step;return;}
    auto& v=c->view.personal;
    const auto current=v.photo?v.photo->file:std::wstring{};
    if(!v.photo){v.status=L"正在打开照片";c->dirty=true;}
    // The worker only sees immutable paths and a stable root handle. The UI
    // reads decoded only after joining, including after a profile replacement.
    try{
        decoder=std::jthread([this,path=folder,current,step,host=app.root()](std::stop_token token){
            if(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))){
                try{decoded=personal::nextPhoto(path,current,step,token);}
                catch(...){decoded={};}
                CoUninitialize();
            }
            PostMessageW(host,photoReady,0,0);
        });
    }catch(...){
        v.status=L"无法打开照片";c->dirty=true;
    }
}
void PersonalController::finish(App& app){
    if(!decoder.joinable())return;
    const bool discard=decoder.get_stop_token().stop_requested();
    decoder.join();
    auto album=std::exchange(decoded,{});
    auto c=photoCard(app);
    if(!c||folder.empty()||!active(*c)){queued=0;return;}
    auto& v=c->view.personal;
    if(discard&&!queued&&!v.photo){
        // A fast hide/show or layout restore can outlive an interrupted
        // first decode. Restart it with the current folder, never the old one.
        request(app,1);
        return;
    }
    if(!discard){
        v.previous=!app.reduced&&!app.contrast&&album.image&&v.photo&&
                   album.image->file!=v.photo->file&&exposed(*c)?v.photo:nullptr;
        v.fade=v.previous?0.f:1.f;
        v.fadeStart=GetTickCount64();
        v.photo=std::move(album.image);
        v.total=album.multiple?2:v.photo?1:0;
        v.status=v.photo?L"":L"没有可用的照片";
        c->dirty=true;
        if(app.test){
            SetPropW(c->hwnd,L"PhotoReady",HANDLE(INT_PTR(v.total)));
            SetPropW(c->hwnd,L"PhotoSequence",HANDLE(INT_PTR(GetPropW(c->hwnd,L"PhotoSequence"))+1));
        }
    }
    if(queued)request(app,std::exchange(queued,0));
    else if(v.total>1)SetTimer(c->hwnd,photoTimer,slideInterval,nullptr);
}
bool photoTransition(Card& c){
    auto& v=c.view.personal;
    if(!v.previous)return false;
    const float t=c.app->reduced||c.app->contrast?1.f:
        std::min(1.f,float(GetTickCount64()-v.fadeStart)/460.f);
    v.fade=t*t*(3.f-2.f*t);
    if(t>=1)v.previous.reset();
    return t<1;
}

void setupPersonal(Card& c){
    if(c.view.kind==Kind::Shelf){
        updateShelf(c);
        // Explorer can retain a target during a profile change. Disconnect
        // callbacks before revoking the HWND, even on a cancelled drag.
        auto registration=std::make_shared<Card*>(&c);
        if(dock::registerDrop(c.hwnd,[registration](Paths paths,POINT p){
            if(auto target=*registration){
                ScreenToClient(target->hwnd,&p);
                if(target->inside(p))addItems(*target,std::move(paths));
            }
        },[registration](POINT p,bool accepted){
            if(auto target=*registration){
                ScreenToClient(target->hwnd,&p);
                const bool over=accepted&&!target->app->modal&&!target->app->editing&&
                                active(*target)&&target->inside(p);
                if(target->view.personal.drop!=over){target->view.personal.drop=over;target->dirty=true;}
            }
        }))c.dropRegistration=std::move(registration);
        else c.view.personal.status=L"点击 ＋ 选择文件";
    }else if(c.view.kind==Kind::Note)c.view.entry.text=c.app->personal.note;
}
void releasePersonal(Card& c){
    if(c.dropRegistration){
        *c.dropRegistration=nullptr;
        if(c.hwnd)RevokeDragDrop(c.hwnd);
        c.dropRegistration.reset();
    }
    if(c.view.kind==Kind::Photos&&c.hwnd){
        KillTimer(c.hwnd,photoTimer);
        c.view.personal={};
    }
}
void personalScroll(Card& c,int amount){
    if(c.view.kind==Kind::Shelf){
        c.view.personal.start+=amount;
        updateShelf(c);
    }else if(c.view.kind==Kind::Photos&&!c.app->personal.folder.empty())
        c.app->personal.request(*c.app,amount);
}
void personalAction(Card& c,int action){
    auto& a=*c.app;
    if(a.modal||a.editing||!active(c))return;
    switch(action){
    case ShelfBack:personalScroll(c,-personal::rows);break;
    case ShelfNext:personalScroll(c,personal::rows);break;
    case ShelfAdd:addItems(c,choose(a,c.hwnd,false));break;
    case PhotoBrowse:a.choosePhotoFolder(c.hwnd);break;
    case PhotoBack:personalScroll(c,-1);break;
    case PhotoNext:personalScroll(c,1);break;
    case NoteOpen:c.beginNote();break;
    case NoteSave:case NoteCancel:c.finishNote(action==NoteSave,true);break;
    default:
        if(action>=ShelfRemove&&action<ShelfRemove+personal::rows){
            a.personal.shelf.remove(c.view.personal.start+action-ShelfRemove);
            c.view.personal.stale=-1;
            a.personal.syncShelf(a);
        }
        break;
    }
}
} // widgets
