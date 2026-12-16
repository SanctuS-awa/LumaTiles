#include "PersonalModel.h"
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <fstream>

namespace widgets::personal {
using Microsoft::WRL::ComPtr;

bool readText(const fs::path& file,int limit,std::wstring& text){
    std::ifstream in(file,std::ios::binary|std::ios::ate);
    if(!in)return false;
    const auto size=in.tellg();
    if(size<0||size>std::streamoff(4*limit+3))return false;
    std::string bytes(size_t(size),'\0');
    if(!in.seekg(0)||!in.read(bytes.data(),size))return false;
    if(bytes.starts_with("\xef\xbb\xbf"))bytes.erase(0,3);
    if(bytes.empty()){text.clear();return true;}
    if(bytes.find('\0')!=std::string::npos)return false;
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),nullptr,0);
    if(n<=0||n>limit)return false;
    std::wstring value(n,L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),value.data(),n))
        return false;
    text=std::move(value);
    return true;
}

bool storeText(const fs::path& file,int limit,const std::wstring& text){
    if(text.size()>size_t(limit)||text.find(L'\0')!=std::wstring::npos||file.parent_path().empty())
        return false;
    std::string bytes(text.size()*4,'\0');
    int n=text.empty()?0:WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),
                                              bytes.data(),int(bytes.size()),nullptr,nullptr);
    if(!n&&!text.empty())return false;
    std::error_code error;
    fs::create_directories(file.parent_path(),error);
    if(error)return false;
    const auto tmp=file.wstring()+L"."+std::to_wstring(GetCurrentProcessId())+L"."+
                   std::to_wstring(GetTickCount64())+L".tmp";
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD count=0;
    const bool ok=WriteFile(h,bytes.data(),DWORD(n),&count,nullptr)&&count==DWORD(n)&&FlushFileBuffers(h);
    CloseHandle(h);
    if(ok&&MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(tmp.c_str());
    return false;
}

bool localPath(const std::wstring& path){
    if(path.size()<3||path.size()>pathLimit||path[1]!=L':'||path[2]!=L'\\'||
       path.find(L':',2)!=std::wstring::npos||path.find(L'\0')!=std::wstring::npos)return false;
    const auto kind=GetDriveTypeW(path.substr(0,3).c_str());
    return kind==DRIVE_FIXED||kind==DRIVE_REMOVABLE||kind==DRIVE_RAMDISK||kind==DRIVE_CDROM;
}

bool available(const std::wstring& path){
    if(!localPath(path))return false;
    const DWORD flags=GetFileAttributesW(path.c_str());
    return flags!=INVALID_FILE_ATTRIBUTES&&!(flags&FILE_ATTRIBUTE_DIRECTORY);
}

int Shelf::add(const std::vector<std::wstring>& paths){
    int inserted=0;
    for(const auto& path:paths){
        if(files.size()>=shelfLimit)break;
        if(!available(path))continue;
        const auto name=fs::path(path).lexically_normal().wstring();
        if(std::none_of(files.begin(),files.end(),[&](const auto& f){
            return CompareStringOrdinal(f.c_str(),-1,name.c_str(),-1,TRUE)==CSTR_EQUAL;
        })){
            files.insert(files.begin()+inserted,name);
            ++inserted;
        }
    }
    return inserted;
}
void Shelf::remove(int index){
    if(index>=0&&index<int(files.size()))files.erase(files.begin()+index);
}

HRESULT copyObject(const std::wstring& path,IDataObject** result){
    if(!result)return E_POINTER;
    *result=nullptr;
    if(!available(path))return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    ComPtr<IDataObject> object;
    auto hr=SHCreateDataObject(nullptr,0,nullptr,nullptr,IID_PPV_ARGS(&object));
    if(FAILED(hr))return hr;
    // HDROP lists end with a second NUL, even if only one file was dragged.
    STGMEDIUM medium{};
    medium.tymed=TYMED_HGLOBAL;
    medium.hGlobal=GlobalAlloc(GHND,sizeof(DROPFILES)+(path.size()+2)*sizeof(wchar_t));
    if(!medium.hGlobal)return E_OUTOFMEMORY;
    auto drop=static_cast<DROPFILES*>(GlobalLock(medium.hGlobal));
    if(!drop){GlobalFree(medium.hGlobal);return E_OUTOFMEMORY;}
    drop->pFiles=sizeof(DROPFILES);
    drop->fWide=TRUE;
    std::memcpy(drop+1,path.data(),path.size()*sizeof(wchar_t));
    GlobalUnlock(medium.hGlobal);
    FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    hr=object->SetData(&format,&medium,TRUE);
    if(FAILED(hr)){ReleaseStgMedium(&medium);return hr;}
    *result=object.Detach();
    return S_OK;
}

namespace {
bool supported(const fs::path& name){
    const auto ext=name.extension().wstring();
    for(auto s:{L".jpg",L".jpeg",L".png",L".webp",L".bmp",L".tiff",L".tif",L".gif",L".heic"})
        if(!_wcsicmp(s,ext.c_str()))return true;
    return false;
}

WICBitmapTransformOptions orientation(IWICBitmapFrameDecode* frame){
    ComPtr<IWICMetadataQueryReader> tags;
    if(FAILED(frame->GetMetadataQueryReader(&tags)))return WICBitmapTransformRotate0;
    for(auto key:{L"/app1/ifd/{ushort=274}",L"/ifd/{ushort=274}"}){
        PROPVARIANT value{};
        if(FAILED(tags->GetMetadataByName(key,&value)))continue;
        int code=value.vt==VT_UI2?value.uiVal:0;
        PropVariantClear(&value);
        constexpr int modes[]={0,0,WICBitmapTransformFlipHorizontal,WICBitmapTransformRotate180,
            WICBitmapTransformFlipVertical,WICBitmapTransformRotate90|WICBitmapTransformFlipHorizontal,
            WICBitmapTransformRotate90,WICBitmapTransformRotate270|WICBitmapTransformFlipHorizontal,
            WICBitmapTransformRotate270};
        if(code>0&&code<9)return WICBitmapTransformOptions(modes[code]);
    }
    return WICBitmapTransformRotate0;
}

std::shared_ptr<Photo> decode(IWICImagingFactory* wic,const std::wstring& file){
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT w{},h{};
    if(FAILED(wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))||
       FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||
       !w||!h||w>32768||h>32768||uint64_t(w)*h>64000000)return {};
    // A decoded frame never holds an open source file or a full-size camera bitmap.
    const auto rotate=orientation(frame.Get());
    const UINT edge=std::max(w,h);
    const UINT target=std::min(edge,1280u);
    ComPtr<IWICBitmapScaler> scale;
    if(FAILED(wic->CreateBitmapScaler(&scale))||
       FAILED(scale->Initialize(frame.Get(),std::max(1u,w*target/edge),std::max(1u,h*target/edge),
                                WICBitmapInterpolationModeFant)))return {};
    IWICBitmapSource* source=scale.Get();
    ComPtr<IWICBitmapFlipRotator> rotator;
    if(rotate!=WICBitmapTransformRotate0){
        if(FAILED(wic->CreateBitmapFlipRotator(&rotator))||
           FAILED(rotator->Initialize(source,rotate)))return {};
        source=rotator.Get();
    }
    ComPtr<IWICFormatConverter> pixels;
    if(FAILED(wic->CreateFormatConverter(&pixels))||
       FAILED(pixels->Initialize(source,GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                 nullptr,0,WICBitmapPaletteTypeCustom))||
       FAILED(pixels->GetSize(&w,&h))||!w||!h||w>1280||h>1280)return {};
    auto out=std::make_shared<Photo>();
    out->pixels.resize(w*h*4);
    if(FAILED(pixels->CopyPixels(nullptr,w*4,UINT(out->pixels.size()),out->pixels.data())))return {};
    out->width=w;out->height=h;out->file=file;
    return out;
}
}

Album nextPhoto(const std::wstring& directory,const std::wstring& current,int step,std::stop_token cancel){
    if(!localPath(directory)||cancel.stop_requested())return {};
    const auto flags=GetFileAttributesW(directory.c_str());
    if(flags==INVALID_FILE_ATTRIBUTES||!(flags&FILE_ATTRIBUTE_DIRECTORY)||
       (flags&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE)))return {};
    std::vector<std::wstring> files;
    std::error_code ec;
    for(fs::directory_iterator it(directory,ec),end;!ec&&it!=end;it.increment(ec)){
        if(cancel.stop_requested())return {};
        const auto& name=it->path();
        if(!supported(name))continue;
        const DWORD attr=GetFileAttributesW(name.c_str());
        if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_HIDDEN|
                 FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS|
                 FILE_ATTRIBUTE_RECALL_ON_OPEN))continue;
        files.push_back(name.wstring());
        if(files.size()==4096)break;
    }
    if(files.empty()||cancel.stop_requested())return {};
    std::sort(files.begin(),files.end());
    const auto existing=std::find(files.begin(),files.end(),current);
    const int n=int(files.size()),direction=step<0?-1:1;
    int i=existing==files.end()?(direction<0?n-1:0):(int(existing-files.begin())+direction+n)%n;
    ComPtr<IWICImagingFactory> wic;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic))))return {};
    for(int tries=0;tries<std::min(n,48)&&!cancel.stop_requested();++tries,i=(i+direction+n)%n){
        if(auto frame=decode(wic.Get(),files[i]))return {frame,n>1&&frame->file!=current};
    }
    return {};
}
} // widgets::personal
