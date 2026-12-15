#pragma once
#include <algorithm>
#include <cmath>

namespace luma {
// The laboratory and old settings files number the balanced preset first.
constexpr int glassAnchor(int preset){return preset==1?0:preset==2?100:50;}
constexpr int nearestGlassPreset(int percent){return percent<25?1:percent>75?2:0;}

struct Material {
    float ior=1.50f, thickness=0.43f, sag=0.145f, roughness=0.018f;
    float lightAngle=235.f, reflection=1.f, dispersion=0.003f;
    float adaptive=1.f; // The shader accepts a continuous environment response.
};
struct Settings {
    Material mat;
    float pressure=1.f, response=1.f;
    bool refraction=true, dispersion=false, hold=false;
    int scene=0; // 0 彩色斜纹 1 亮色 2 暗色 3 密网格 4 自然照片 5 自选图片 6 桌面壁纸 7 WGC实验 8 简化材质
    int view=0; // 0 材质 1 法线 2 直达位移
    int shape=0; // 0 464x68 r20 1 240x76 r22 2 680x64 r18 3 160x128 r38
    int preset=0;
    int glassPercent() const {return percent;}
    void applyGlassPercent(int value) {
        percent=std::clamp(value,0,100);
        preset=nearestGlassPreset(percent);
        mat=Material{};
        dispersion=false;
        if(percent<=50){
            const float t=percent/50.f;
            mat.roughness=std::lerp(.012f,mat.roughness,t);
            mat.adaptive=t;
        }else{
            const float t=(percent-50)/50.f;
            mat.thickness=std::lerp(mat.thickness,.55f,t);
            mat.sag=std::lerp(mat.sag,.16f,t);
            mat.roughness=std::lerp(mat.roughness,.065f,t);
        }
    }
    void applyPreset(int p){applyGlassPercent(glassAnchor(p));}
private:
    int percent=50;
};
}
