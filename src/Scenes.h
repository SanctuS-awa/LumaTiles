#pragma once
#include "Renderer.h"
namespace luma {
struct Scene {
    ComPtr<ID3D11ShaderResourceView> texture;
    unsigned w{},h{};
    void load(ID3D11Device* device,int id,unsigned width,unsigned height,const std::wstring& path={});
};
std::wstring photo(int index);
}
