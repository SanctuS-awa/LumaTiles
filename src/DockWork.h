#pragma once
#include "DockShell.h"
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <ole2.h>

namespace dock {
// Keep slow shell icon handlers away from input and never write an older
// layout after a newer one. Only the UI thread consumes completed artwork.
struct Artwork {
    std::wstring path, title;
    std::shared_ptr<HICON__> image;
};
class Work {
    std::mutex gate;
    std::condition_variable ready;
    std::deque<Config> commits;
    std::deque<std::wstring> requests;
    std::vector<Artwork> results;
    bool closing=false;
    std::thread writer,decoder;
public:
    static constexpr UINT loaded=WM_APP+8, failed=WM_APP+9;
    void start(HWND window,const std::wstring& folder) {
        writer=std::thread([this,window,folder]{
            for(;;){
                std::unique_lock lock(gate);
                ready.wait(lock,[this]{return closing||!commits.empty();});
                if(commits.empty())return;
                Config value=std::move(commits.front());
                commits.pop_front();
                lock.unlock();
                try{ if(save(folder,value))continue; }catch(...){}
                PostMessageW(window,failed,0,0);
            }
        });
        decoder=std::thread([this,window]{
            const HRESULT init=OleInitialize(nullptr);
            for(;;){
                std::unique_lock lock(gate);
                ready.wait(lock,[this]{return closing||!requests.empty();});
                if(closing)break;
                auto path=std::move(requests.front());
                requests.pop_front();
                lock.unlock();
                try {
                    Artwork art{path,label(path),{icon(path,128),DestroyIcon}};
                    lock.lock();
                    results.push_back(std::move(art));
                    lock.unlock();
                    PostMessageW(window,loaded,0,0);
                } catch(...) {}
            }
            if(SUCCEEDED(init))OleUninitialize();
        });
    }
    void write(const Config& config){
        std::lock_guard lock(gate);
        commits.push_back(config);
        ready.notify_all();
    }
    void fetch(std::deque<std::wstring> paths){
        std::lock_guard lock(gate);
        requests=std::move(paths);
        ready.notify_all();
    }
    std::vector<Artwork> take(){
        std::lock_guard lock(gate);
        std::vector<Artwork> out;
        results.swap(out);
        return out;
    }
    void stop(){
        {
            std::lock_guard lock(gate);
            closing=true;
            ready.notify_all();
        }
        if(writer.joinable())writer.join();
        if(decoder.joinable())decoder.join();
    }
    ~Work(){stop();}
};
}
