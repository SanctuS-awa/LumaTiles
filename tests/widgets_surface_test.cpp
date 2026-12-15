#include "Surface.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using luma::inside;
using luma::Shape;
using luma::Surface;

void expect(bool value, const char* message){
    if(!value) throw std::runtime_error(message);
}

void exerciseContour(Shape s){
    expect(!inside(s,0,0) && !inside(s,3,3),"corner must not grab input");
    expect(!inside(s,-.1f,84) && !inside(s,s.width,84),"side hit out of bounds");
    expect(!inside(s,std::numeric_limits<float>::quiet_NaN(),84),"non-finite input");
    expect(inside(s,s.width/2,.1f),"top edge cut off");
    expect(inside(s,84,84),"centre must be interactive");
    // At the diagonal the cut is approximately .293 radius. At the nominal
    // radius a circular arc would already be straight, but this curve bends.
    expect(!inside(s,7.8f,7.8f) && inside(s,8.05f,8.05f),"incorrect diagonal");
    expect(!inside(s,s.radius,.1f) && inside(s,s.radius,.5f),"missing curved shoulder");
    for(float scale : {1.f,1.25f,1.5f,2.f}){
        const Shape scaled{s.width*scale,s.height*scale,s.radius*scale,s.continuous};
        for(int y=0;y<41;y++) for(int x=0;x<41;x++){
            float a=x+.25f,b=y+.25f;
            bool mask=inside(s,a,b);
            expect(mask==inside(scaled,a*scale,b*scale),"DPI-sensitive coverage");
            expect(mask==inside(s,s.width-a,b) && mask==inside(s,a,s.height-b),
                "asymmetric aperture");
        }
    }
}

void exerciseMembrane(Shape s){
    Surface mesh(s);
    expect(mesh.residual<1e-8,"membrane did not converge");
    expect(mesh.indices.size()==size_t(mesh.rows-1)*(mesh.columns-1)*6,"index count");
    for(auto i:mesh.indices) expect(i<mesh.vertices.size(),"index out of range");
    auto at=[&](int i,int j)->const luma::Vertex&{
        return mesh.vertices[size_t(j)*mesh.columns+i];
    };
    auto& peak=at(mesh.columns/2,mesh.rows/2);
    // The rounded square encloses a disk of diameter 1 and is bounded
    // by an infinite strip of width 1, in normalized coordinates.
    expect(peak.u>.25f && peak.u<.50f,"incorrect central potential");
    expect(std::abs(peak.gx)+std::abs(peak.gy)<1e-6f,"tilted centre");
    float span=std::min(s.width,s.height);
    for(int j=0;j<mesh.rows;j++) for(int i=0;i<mesh.columns;i++){
        auto& v=at(i,j);
        expect(std::isfinite(v.u+v.gx+v.gy) && v.u>=0,"invalid vertex");
        if(v.u==0) continue;
        expect(inside(s,s.width*.5f+v.x*span,s.height*.5f+v.y*span),
               "membrane extends beyond hit region");
        auto& mirror=at(mesh.columns-i-1,mesh.rows-j-1);
        expect(std::abs(v.u-mirror.u)<1e-6f && std::abs(v.gx+mirror.gx)<2e-5f &&
               std::abs(v.gy+mirror.gy)<2e-5f,"asymmetric membrane");
    }
}
}

int main(){
    try{
        for(Shape shape : {Shape{168,168,27,true},Shape{350,168,27,true}}){
            Shape legacy{shape.width,shape.height,shape.radius};
            expect(!legacy.continuous && inside(legacy,legacy.radius,.1f),
                   "Dock/lab must retain the traditional corner");
            exerciseContour(shape);
            exerciseMembrane(shape);
        }
        std::cout<<"Small and medium contours, four DPI scales and membrane symmetry OK\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
