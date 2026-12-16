#include "PersonalModel.h"
#include "DockShell.h"
#include <shlobj.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <fstream>
#include <iostream>
using namespace widgets::personal;
#define REQUIRE(x) do {if(!(x)){std::cerr<<"Failed at "<<__LINE__<<" " #x "\n";return 1;}}while(0)

int run(){
    const auto dir=fs::temp_directory_path()/(L"LumaTiles-Personal-"+std::to_wstring(GetCurrentProcessId())+
        L"-"+std::to_wstring(GetTickCount64()));
    REQUIRE(fs::create_directory(dir));
    auto note=dir/noteFile;
    std::wstring restored,content=L"今天 16:30\r\n🌿 把绿萝搬到阳台。";
    REQUIRE(storeText(note,noteLimit,content));
    REQUIRE(!storeText(note,noteLimit,std::wstring(noteLimit+1,L'x')));
    REQUIRE(!storeText(note,noteLimit,std::wstring(1,wchar_t(0xd841))));
    REQUIRE(readText(note,noteLimit,restored)&&restored==content);
    REQUIRE(!readText(note,4,restored)&&restored==content);
    REQUIRE(storeText(dir/albumFile,pathLimit,dir.wstring()));
    REQUIRE(readText(dir/albumFile,pathLimit,restored)&&restored==dir.wstring());
    REQUIRE(storeText(dir/albumFile,pathLimit,L""));
    REQUIRE(readText(dir/albumFile,pathLimit,restored)&&restored.empty());
    std::ofstream(dir/L"0.JPG",std::ios::binary)<<"not a photo";
    REQUIRE(!nextPhoto(dir.wstring(),L"",1).image);
    for(auto name:{L"1.bmp",L"2.bmp"}){
        std::ofstream out(dir/name,std::ios::binary);
        BITMAPFILEHEADER file{0x4d42,62,0,0,54};
        BITMAPINFOHEADER data{40,2,1,1,24,BI_RGB,8,0,0,0,0};
        const BYTE pixels[]{0,0,255,0,255,0,0,0};
        out.write(reinterpret_cast<const char*>(&file),sizeof file);
        out.write(reinterpret_cast<const char*>(&data),sizeof data);
        out.write(reinterpret_cast<const char*>(pixels),sizeof pixels);
    }
    const auto first=nextPhoto(dir.wstring(),L"",1);
    REQUIRE(first.image&&first.multiple&&first.image->file==(dir/L"1.bmp"));
    REQUIRE(first.image->width==2&&first.image->height==1&&first.image->pixels[2]==255);
    const auto next=nextPhoto(dir.wstring(),first.image->file,1);
    REQUIRE(next.image&&next.image->file==dir/L"2.bmp");
    const auto back=nextPhoto(dir.wstring(),next.image->file,-1);
    REQUIRE(back.image&&back.image->file==first.image->file);
    std::stop_source cancel;cancel.request_stop();
    REQUIRE(!nextPhoto(dir.wstring(),L"",1,cancel.get_token()).image);

    Shelf shelf;
    REQUIRE(!localPath(L"\\\\host\\share")&&!localPath(L"shell:AppsFolder"));
    REQUIRE(!localPath(note.wstring()+L":stream"));
    REQUIRE(shelf.add({dir.wstring(),note.wstring(),note.wstring(),(dir/L"missing").wstring()})==1);
    REQUIRE(shelf.add({first.image->file,next.image->file})==2&&shelf.files[2]==note);
    shelf.remove(0);
    REQUIRE(available(first.image->file)&&shelf.files[0]==next.image->file);
    Microsoft::WRL::ComPtr<IDataObject> data;
    REQUIRE(SUCCEEDED(copyObject(note.wstring(),&data)));
    FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium{};
    REQUIRE(SUCCEEDED(data->GetData(&format,&medium)));
    const auto h=reinterpret_cast<HDROP>(medium.hGlobal);
    REQUIRE(DragQueryFileW(h,UINT(-1),nullptr,0)==1);
    wchar_t path[2048]{};
    REQUIRE(DragQueryFileW(h,0,path,2048)==note.wstring().size()&&path==note);
    ReleaseStgMedium(&medium);
    // Run a full local OLE handshake against the same drop implementation
    // used by the shelf, without initiating a drag on the user's desktop.
    Shelf incoming;
    bool preview=false;
    Microsoft::WRL::ComPtr<IDropTarget> target;
    target.Attach(dock::makeDropTarget(
        [&](std::vector<std::wstring> paths,POINT){incoming.add(paths);},
        [&](POINT,bool valid){preview=valid;}));
    DWORD effects=DROPEFFECT_COPY|DROPEFFECT_MOVE;
    REQUIRE(SUCCEEDED(target->DragEnter(data.Get(),MK_LBUTTON,{},&effects)));
    REQUIRE(preview&&effects==DROPEFFECT_COPY&&incoming.files.empty());
    REQUIRE(SUCCEEDED(target->DragLeave())&&!preview&&incoming.files.empty());
    REQUIRE(SUCCEEDED(target->DragEnter(data.Get(),MK_LBUTTON,{},&effects)));
    REQUIRE(SUCCEEDED(target->Drop(data.Get(),0,{},&effects)));
    REQUIRE(!preview&&effects==DROPEFFECT_COPY&&incoming.files.size()==1&&incoming.files[0]==note);
    effects=DROPEFFECT_MOVE;
    REQUIRE(SUCCEEDED(target->DragEnter(data.Get(),MK_LBUTTON,{},&effects)));
    REQUIRE(!preview&&!effects&&SUCCEEDED(target->DragLeave()));
    REQUIRE(fs::remove(next.image->file));
    REQUIRE(FAILED(copyObject(shelf.files[0],&data)));
    REQUIRE(readText(note,noteLimit,restored)&&restored==content);
    REQUIRE(fs::remove(note)&&fs::remove(dir/L"0.JPG")&&fs::remove(first.image->file));
    REQUIRE(fs::remove(dir/albumFile)&&fs::remove(dir));
    std::cout<<"PASS UTF-8 note, album decode/fallback/next/back/cancel, shelf references + CF_HDROP\n";
    return 0;
}
int main(){
    REQUIRE(SUCCEEDED(OleInitialize(nullptr)));
    int status=run();
    OleUninitialize();
    return status;
}
