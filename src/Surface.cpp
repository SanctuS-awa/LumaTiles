#include "Surface.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace luma {
namespace {
double depthAt(double w, double h, double radius, double x, double y, bool continuous) noexcept {
    if(!continuous) {
        const double a=std::abs(x)-w/2+radius, b=std::abs(y)-h/2+radius;
        return radius-std::hypot(std::max(a,0.),std::max(b,0.))-std::min(0.,std::max(a,b));
    }
    // A cubic superellipse approaches a straight edge with zero curvature.
    // Scale the reach to preserve the original diagonal inset. See Glass.hlsl.
    const double r=std::clamp(1.42*radius,0.,.5*std::min(w,h));
    const double a=std::abs(x)-w*.5+r, b=std::abs(y)-h*.5+r;
    if(a<=0 || b<=0) return r-std::max(a,b);
    return r-std::cbrt(a*a*a+b*b*b);
}
}

bool inside(Shape shape, float x, float y) noexcept {
    if(!(x>=0 && y>=0 && x<shape.width && y<shape.height)) return false;
    const double r=std::clamp(double(shape.radius),0.,.5*std::min(shape.width,shape.height));
    return depthAt(shape.width,shape.height,r,x-shape.width*.5,y-shape.height*.5,
                   shape.continuous)>=0.;
}

// Poisson membrane in short-side units. Shortley-Weller distances account
// for the true contour between grid points, including non-circular corners.
Surface::Surface(Shape shape,int resolution) {
    double span=std::min(shape.width,shape.height);
    if(!std::isfinite(shape.width+shape.height+shape.radius) || !(span>0) || resolution<8 || resolution>256 ||
        std::max(shape.width,shape.height)>32*span) throw std::invalid_argument("surface bounds");
    double w=shape.width/span,h=shape.height/span,r=std::clamp(shape.radius/span,0.,.5);
    auto cells=[&](double length){return 2*int(std::ceil(length*resolution*.5));};
    int nx=cells(w),ny=cells(h);
    const int stride=columns=nx+3;
    rows=ny+3;
    int count=stride*rows;
    double dx=w/nx, dy=h/ny;
    std::vector<double> d(count),u(count);
    vertices.resize(count);
    indices.reserve((columns-1)*(rows-1)*6);
    for(int j=0;j<rows;j++) for(int i=0;i<columns;i++){
        int p=j*stride+i;
        double x=(i-1-nx/2)*dx, y=(j-1-ny/2)*dy;
        d[p]=depthAt(w,h,r,x,y,shape.continuous);
        if(d[p]<1e-10) d[p]=std::min(d[p],0.);
        vertices[p]={float(x),float(y),0,0,0};
        if(i && j){
            uint32_t m=p, l=p-stride;
            indices.insert(indices.end(),{l-1,l,m-1,m-1,l,m});
        }
    }
    struct Stencil{int p; double a,b,c,e,f;};
    std::vector<Stencil> cellsToSolve;
    auto frac=[&](int p,int n){ return d[n]>=0 ? 1. : d[p]/(d[p]-d[n]); };
    // Red-black SOR. The strip solution accelerates initialisation along a
    // long straight span. It is never used as the result or an optical mask.
    // Rounded rectangles are symmetric about both axes. Enforce the mirror
    // boundary on their centre lines, then reflect the potential, never rays.
    const int mx=1+nx/2,my=1+ny/2;
    for(int parity=0;parity<2;parity++)
        for(int j=2;j<=my;j++) for(int i=2+((j+parity)&1);i<=mx;i+=2) {
            int p=j*stride+i;
            if(d[p]<=0) continue;
            double l=dx*frac(p,p-1),t=dy*frac(p,p-stride);
            double rr=dx*frac(p,p+1),b=dy*frac(p,p+stride);
            double a=2/(l*(l+rr)),c=2/(t*(t+b)),e=2/(b*(b+t)),f=2/(rr*(l+rr));
            double inv=1/(a+c+e+f);
            if(i==mx){a+=f;f=0;}
            if(j==my){c+=e;e=0;}
            cellsToSolve.push_back({p,a*inv,f*inv,c*inv,e*inv,4*inv});
            u[p]=2*d[p]*(1-d[p]);
        }
    const double omega=2/(1+2.55/resolution);
    for(iterations=1;iterations<=resolution*14;iterations++){
        residual=0;
        for(const auto& k:cellsToSolve) {
            int p=k.p;
            double correction=k.f+k.a*u[p-1]+k.b*u[p+1]+k.c*u[p-stride]+k.e*u[p+stride]-u[p];
            u[p]+=omega*correction;
            residual=std::max(residual,std::abs(correction));
        }
        if(residual<1.e-9) break;
    }
    if(!(residual<1.e-8)) throw std::runtime_error("membrane convergence");
    for(int j=2;j<=ny;j++) for(int i=2;i<=nx;i++){
        u[j*stride+i]=u[std::min(j,2*my-j)*stride+std::min(i,2*mx-i)];
    }
    for(int p=0;p<count;p++) if(d[p]>0){
        auto slope=[&](int step,double delta){
            double a=frac(p,p-step),b=frac(p,p+step);
            return float(((u[p+step]-u[p])*a/b+(u[p]-u[p-step])*b/a)/((a+b)*delta));
        };
        vertices[p].u=float(std::max(0.,u[p]));
        vertices[p].gx=slope(1,dx);
        vertices[p].gy=slope(stride,dy);
    }
    // Continue the derivative outside the aperture; coverage comes from
    // analytic pixel distance, not the discretised boundary of the mesh.
    for(int p=0;p<count;p++) if(d[p]<=0){
        int q=p;
        for(int n=0;n<5 && d[q]<=0;n++){
            int near=q;
            for(int off:{1,-1,stride,-stride})
                if(q+off>=0 && q+off<count && d[q+off]>d[near]) near=q+off;
            q=near;
        }
        vertices[p].gx=vertices[q].gx;
        vertices[p].gy=vertices[q].gy;
    }
}
}
