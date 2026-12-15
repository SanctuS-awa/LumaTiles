// A silent SMTC publisher. No system session enumeration, playback or global input.
#include "FakePlayer.h"
#include <shobjidl.h>
#include <shcore.h>
#include <systemmediatransportcontrolsinterop.h>
#include <wincodec.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace winrt::Windows::Media;
using namespace winrt::Windows::Storage::Streams;
using namespace std::chrono_literals;
using winrt::check_hresult;

// Original artwork for the two offline tracks. Supply a genuine PNG stream
// through the player's Thumbnail property, never through a widget test hook.
RandomAccessStreamReference cover(bool night) {
    constexpr int n=256;
    std::vector<DWORD> pixels(n*n);
    auto mix=[](DWORD a,DWORD b,float t) {
        DWORD out=0xff000000;
        t=std::clamp(t,0.f,1.f);
        for(int shift=0;shift<=16;shift+=8) {
            float p=float((a>>shift)&255),q=float((b>>shift)&255);
            out|=DWORD(std::lerp(p,q,t))<<shift;
        }
        return out;
    };
    for(int j=0;j<n;++j)for(int i=0;i<n;++i) {
        float x=float(i)/n,y=float(j)/n,dx=x-(night?.33f:.66f);
        float d=std::hypot(dx,y-.34f);
        DWORD sky=night?mix(0x0b1240,0x239ac6,y*1.45f):mix(0x7f407e,0xffbc79,y*1.85f);
        DWORD c=mix(sky,night?0x76edff:0xff9d62,.66f*std::exp(-7*d));
        if(night&&((i*4847u+j*113u+i*j*503u)%991u)<2)c=0xd5eaff;
        c=mix(c,night?0xe4ffff:0xfff6c1,(.133f-d)*n);
        for(int layer=0;layer<3;++layer) {
            float u=layer*3.5f+(night?1-x:x);
            float edge=.50f+layer*.09f+.07f*std::sin(5*u)+.025f*std::cos(12*u)+.007f*std::sin(67*u);
            c=mix(c,mix(night?0x426eae:0xc45762,night?0x091942:0x361942,layer*.5f),(y-edge)*n);
        }
        if(y>.74f){
            float ripple=.016f*std::sin(342*y)+.032f*std::cos(y*137);
            c=mix(night?0x306699:0xcb6789,0x231440,(y-.74f)*4);
            if(std::abs(dx+ripple)<(.94f-y)*.53f&&j%4!=1)c=mix(c,night?0x86fcff:0xffdd99,.88f);
        }
        pixels[j*n+i]=c;
    }
    auto wic=winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    winrt::com_ptr<IStream> stream;
    check_hresult(CreateStreamOnHGlobal(nullptr,TRUE,stream.put()));
    winrt::com_ptr<IWICBitmapEncoder> encoder;
    check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.put()));
    check_hresult(encoder->Initialize(stream.get(),WICBitmapEncoderNoCache));
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    check_hresult(encoder->CreateNewFrame(frame.put(),nullptr));
    check_hresult(frame->Initialize(nullptr));
    check_hresult(frame->SetSize(n,n));
    auto format=GUID_WICPixelFormat32bppBGRA;
    check_hresult(frame->SetPixelFormat(&format));
    check_hresult(frame->WritePixels(n,n*4,n*n*4,reinterpret_cast<BYTE*>(pixels.data())));
    check_hresult(frame->Commit());
    check_hresult(encoder->Commit());
    check_hresult(stream->Seek({},STREAM_SEEK_SET,nullptr));
    IRandomAccessStream source{nullptr};
    check_hresult(CreateRandomAccessStreamOverStream(stream.get(),BSOS_DEFAULT,
                  winrt::guid_of<IRandomAccessStream>(),winrt::put_abi(source)));
    return RandomAccessStreamReference::CreateFromStream(source);
}

void publish(HWND w) {
    auto interop=winrt::get_activation_factory<SystemMediaTransportControls,
                                               ISystemMediaTransportControlsInterop>();
    SystemMediaTransportControls smtc{nullptr};
    check_hresult(interop->GetForWindow(w,winrt::guid_of<SystemMediaTransportControls>(),winrt::put_abi(smtc)));
    auto display=smtc.DisplayUpdater();
    auto art=std::array{cover(false),cover(true)};
    auto song=[&](bool night) {
        display.ClearAll();
        display.Type(MediaPlaybackType::Music);
        auto tags=display.MusicProperties();
        tags.Title(night?fixture::second:fixture::first);
        tags.Artist(fixture::artist);
        tags.AlbumTitle(L"海岸线");
        display.Thumbnail(art[night]);
        display.Update();
    };
    constexpr UINT button=WM_APP+605;
    auto handler=smtc.ButtonPressed(winrt::auto_revoke,[w](auto const&,auto const& args){
        PostMessageW(w,button,WPARAM(args.Button()),0);
    });
    SystemMediaTransportControlsTimelineProperties timeline;
    timeline.StartTime(0s);
    timeline.MinSeekTime(0s);
    timeline.EndTime(60s);
    timeline.MaxSeekTime(60s);
    smtc.IsEnabled(true);
    smtc.IsPlayEnabled(true);
    smtc.IsPauseEnabled(true);
    smtc.IsNextEnabled(true);
    smtc.IsPreviousEnabled(true);
    smtc.PlaybackRate(1.);
    bool playing=true,stall=false,night=false;
    song(night);
    smtc.PlaybackStatus(MediaPlaybackStatus::Playing);
    const auto start=GetTickCount64();
    ULONGLONG next=0,stamp=start,pos=0;
    auto position=[&]{return pos+(playing&&!stall?GetTickCount64()-stamp:0);};
    bool closing=false;
    while(IsWindow(w)&&GetTickCount64()-start<90000) {
        MSG m;
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
            // Close the published session before destroying its owner HWND.
            if(m.hwnd==w&&m.message==WM_CLOSE){closing=true;break;}
            if(m.hwnd==w&&m.message==button) {
                pos=position();stamp=GetTickCount64();stall=false;
                using B=SystemMediaTransportControlsButton;
                switch(B(m.wParam)) {
                case B::Pause: playing=false;break;
                case B::Play: playing=true;break;
                case B::Next: case B::Previous:
                    night=!night;pos=0;playing=true;song(night);break;
                default: break;
                }
                smtc.PlaybackStatus(playing?MediaPlaybackStatus::Playing:MediaPlaybackStatus::Paused);
            }else if(m.hwnd==w&&(m.message==fixture::seek||m.message==fixture::freeze||m.message==fixture::release)) {
                stall=m.message==fixture::freeze;
                pos=std::min<ULONGLONG>(m.wParam,59000);stamp=GetTickCount64();
            }else{
                TranslateMessage(&m);DispatchMessageW(&m);continue;
            }
            next=0;
        }
        if(closing||!IsWindow(w))break;
        if(!next||(playing&&GetTickCount64()>=next)){
            timeline.Position(std::chrono::milliseconds(position()));
            smtc.UpdateTimelineProperties(timeline);
            next=GetTickCount64()+(stall?130:300);
        }
        MsgWaitForMultipleObjectsEx(0,nullptr,24,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    smtc.PlaybackStatus(MediaPlaybackStatus::Closed);
    smtc.IsEnabled(false);
}
}

int main(){
    int code=0;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    HWND w=nullptr;
    try{
        winrt::check_hresult(SetCurrentProcessExplicitAppUserModelID(L"LumaMusic.QA.Synthetic"));
        w=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",fixture::window,WS_POPUP,
                          0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!w)winrt::throw_last_error();
        publish(w);
    }catch(const winrt::hresult_error& error){
        std::fprintf(stderr,"Test SMTC error 0x%08X %s\n",unsigned(error.code().value),
                     winrt::to_string(error.message()).c_str());
        code=1;
    }
    if(IsWindow(w))DestroyWindow(w);
    winrt::uninit_apartment();
    return code;
}
