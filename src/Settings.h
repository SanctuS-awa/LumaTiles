#pragma once
namespace luma {
struct Material {
    float ior=1.50f, thickness=0.43f, sag=0.145f, roughness=0.018f;
    float lightAngle=235.f, reflection=1.f, dispersion=0.003f;
    bool adaptive=true;
};
struct Settings {
    Material mat;
    float pressure=1.f, response=1.f;
    bool refraction=true, dispersion=false, hold=false;
    int scene=0; // 0 彩色斜纹 1 亮色 2 暗色 3 密网格 4 自然照片 5 自选图片 6 桌面壁纸 7 WGC实验 8 简化材质
    int view=0; // 0 材质 1 法线 2 直达位移
    int shape=0; // 0 464x68 r20 1 240x76 r22 2 680x64 r18 3 160x128 r38
    int preset=0;
    void applyPreset(int p) {
        preset=p; mat=Material{}; dispersion=false;
        if(p==1) { mat.roughness=.012f; mat.adaptive=false; } // 清透
        if(p==2) { mat.thickness=.55f; mat.sag=.16f; mat.roughness=.065f; } // 厚晶
    }
};
}
