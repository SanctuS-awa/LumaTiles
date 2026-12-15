#include "Surface.h"
#include "Motion.h"
#include <iostream>
#include <cmath>
using namespace luma;
int main(){
    for(auto s:{shapes[0],shapes[1],shapes[2],shapes[3],Shape{100,100,50}}){
        Surface field(s);
        double error=0,sym=0;
        for(size_t i=0;i<field.vertices.size();i++) {
            auto v=field.vertices[i], opposite=field.vertices[field.vertices.size()-1-i];
            if(!std::isfinite(v.gx+v.gy+v.u) || v.u<0) return 1;
            sym=std::max(sym,double(std::abs(v.u-opposite.u)));
            if(s.width==100) error=std::max(error,double(std::abs(v.u-std::max(.25f-v.x*v.x-v.y*v.y,0.f))));
        }
        float center=field.vertices[field.vertices.size()/2].u;
        std::cout<<s.width<<" x "<<s.height<<" center "<<center<<" symmetry "<<sym<<" disk error "<<error<<" residual "<<field.residual<<" sweeps "<<field.iterations<<'\n';
        if(sym>.00001 || error>.00025 || center<.249f || center>.501f || (s.width==464 && center<.499f)) return 2;
    }
    for(float hz:{60.f,120.f,240.f}){
        Motion m;
        for(int i=0;i<int(hz);i++) m.tick(1/hz,1,i<hz/4,i<hz/3,i<hz/2,false);
        if(m.force.x||m.light.x||m.lift.x) return 3;
        m.tick(.001f,1,true,true,true,true);
        if(m.force.x!=1||m.light.x!=1||m.lift.x!=1) return 4;
    }
}
