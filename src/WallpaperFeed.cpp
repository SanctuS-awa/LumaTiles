#include "WallpaperFeed.h"
#include <chrono>

namespace dock {
bool WallpaperFeed::request(HWND host,const Request& job){
    std::lock_guard lock(gate);
    if(state!=State::Idle)return false;
    if(!worker.joinable()){
        try{worker=std::thread(&WallpaperFeed::run,this,host);}
        catch(...){return false;}
    }
    current=job;
    state=State::Requested;
    signal.notify_one();
    return true;
}
bool WallpaperFeed::take(Result& result){
    std::lock_guard lock(gate);
    if(state!=State::Ready)return false;
    result=std::move(output);
    state=State::InUse;
    return true;
}
void WallpaperFeed::release(){
    std::lock_guard lock(gate);
    if(state==State::InUse)state=State::Idle;
    signal.notify_one();
}
void WallpaperFeed::stop(){
    if(!worker.joinable())return;
    {
        std::lock_guard lock(gate);
        state=State::Stopping;
        signal.notify_one();
    }
    worker.join();
}
void WallpaperFeed::run(HWND host){
    using namespace std::chrono;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    std::unique_ptr<luma::WallpaperFrame> frame;
    WallpaperHistory history;
    Request previous;
    std::unique_lock lock(gate);
    while(state!=State::Stopping){
        if(state!=State::Requested){
            if(frame&&state==State::Idle){
                if(signal.wait_for(lock,seconds(5))==std::cv_status::timeout && state==State::Idle){
                    // Static mode, occlusion or a suspended display.
                    frame.reset();history.reset();
                }
            }else signal.wait(lock);
            continue;
        }
        Result result;
        result.request=current;
        lock.unlock();
        const auto& job=result.request;
        auto start=steady_clock::now();
        try{
            if(!frame)frame=std::make_unique<luma::WallpaperFrame>();
            if(previous.generation!=job.generation || previous.monitor!=job.monitor ||
               previous.source!=job.source)history.reset();
            previous=job;
            if(frame->read(job.monitor) && frame->source()==job.source){
                result.delta=history.compare(frame->pixels(),frame->bounds(),job.areas);
                result.frame=frame.get();
            }else history.reset();
        }catch(...){history.reset();}
        result.elapsed=unsigned(duration_cast<milliseconds>(steady_clock::now()-start).count());
        lock.lock();
        if(state==State::Stopping)break;
        state=State::Ready;
        output=std::move(result);
        if(!PostMessageW(host,ready,0,0)){
            history.reset();state=State::Idle;
        }
    }
}
}
