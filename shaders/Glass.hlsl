// Derived from liquid-glass-fidelity, see third_party/liquid-glass-fidelity.LICENSE.
#include "glass.hlsli"
cbuffer Frame : register(b0) {
    float2 viewport, centre;
    float2 aperture; float radius, pressure;
    float2 contact; float hover, strength;
    float ior, thickness, sag, roughness;
    float2 key; float reflection, dispersion;
    float2 uvOrigin, uvScale;
    float2 texels; float adaptive, diagnostic;
    float opaqueScene, fallback, lift, hasContact;
    float continuousCorner, highContrast, spare1, spare2;
};
Texture2D<float4> source : register(t0);
Texture2D<float4> reading : register(t1);
SamplerState filtered : register(s0);
RWTexture2D<float4> meter : register(u0);

float3 linearize(float3 c) { return c*(c*(c*.305306011+.682171111)+.012522878); }
float3 encode(float3 c) {
    c=saturate(c);
    return min(12.92*c,max(0.,1.055*pow(c,1./2.4)-.055));
}
float depthAt(float2 p) {
    if(continuousCorner>.5) {
        // Match the solver and hit test in Surface.cpp.
        float reach=min(1.42*radius,.5*min(aperture.x,aperture.y));
        float2 q=abs(p)-aperture*.5+reach;
        if(min(q.x,q.y)<=0.) return reach-max(q.x,q.y);
        return reach-pow(max(1e-12,dot(q*q,q)),1./3.);
    }
    float2 d=abs(p)-aperture*.5+radius;
    return radius-length(max(d,0))-min(0.,max(d.x,d.y));
}
float2 screenUV(float2 p) {return uvOrigin+p*uvScale;}
float4 QuadVS(uint i:SV_VertexID):SV_POSITION {
    return float4(float2((i<<1)&2,i&2)*float2(2,-2)+float2(-1,1),0,1);
}
// Reduce the entire visible aperture to a single exposure + detail reading.
// The compute shader never contributes to surface geometry or UVs.
#ifdef PROFILE_cs
groupshared float4 sums[256];
groupshared float counts[256];
[numthreads(16,16,1)]
void MeterCS(uint3 tid:SV_GroupThreadID,uint i:SV_GroupIndex) {
    float2 p=((tid.xy+.5)/16.-.5)*aperture;
    float k=depthAt(p)>0?1.:0.;
    float2 uv=screenUV(centre+p);
    float lod=max(0.,log2(min(aperture.x,aperture.y)*max(uvScale.x*texels.x,uvScale.y*texels.y)/16.));
    float3 a=linearize(source.SampleLevel(filtered,uv,lod).rgb);
    float3 b=linearize(source.SampleLevel(filtered,uv,lod+1).rgb);
    sums[i]=k*float4(a,dot(a-b,a-b)/3.);
    counts[i]=k;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(int n=128;n>0;n>>=1){
        if(i<uint(n)){ sums[i]+=sums[i+n]; counts[i]+=counts[i+n]; }
        GroupMemoryBarrierWithGroupSync();
    }
    if(!i) {
        float4 mean=sums[0]/max(1.,counts[0]);
        meter[uint2(0,0)]=float4(mean.rgb,sqrt(mean.a));
    }
}
#endif
float4 BackdropPS(float4 position:SV_POSITION):SV_TARGET {
    if(diagnostic==3) return float4(0,0,0,1);
    float span=min(aperture.x,aperture.y);
    float2 p=position.xy-centre;
    float4 mean=reading.Load(int3(0,0,0));
    float detail=adaptive*mean.a/(mean.a+.18);
    float d=max(0.,-depthAt(p+key*span*(.042+.018*pressure)));
    float penumbra=span*(.12+.6*sag+.06*pressure+.06*lift);
    float t=saturate(d/penumbra);
    float blocked=(acos(t)-t*sqrt(max(0.,1.-t*t)))/3.141593;
    float alpha=blocked*(.205+detail*.14)+.04*exp(-d/(.05*span));
    if(opaqueScene>.5) return float4(source.SampleLevel(filtered,screenUV(position.xy),0).rgb*(1.-alpha),1.);
    // Keep the physical shadow intact except for its last samples where a
    // tight, transparent host window would otherwise clip the penumbra.
    float2 available=max(1.,(viewport-aperture)*.5);
    float2 distanceToEdge=min(position.xy,viewport-position.xy)-.5;
    float2 fade=smoothstep(0.,min(span*.08,available*.5),distanceToEdge);
    alpha*=min(fade.x,fade.y);
    return float4(0,0,0,alpha);
}

struct Out {
    float4 pos : SV_POSITION;
    float3 normal : NORMAL;
    float4 data : TEXCOORD0; // back, path, direct offset
    float4 primary : TEXCOORD1;
    float4 secondary : TEXCOORD2;
    float4 rb : TEXCOORD3;
};
Out SurfaceVS(float2 q:POSITION,float3 field:TEXCOORD0){
    GlassSurface s;
    s.span=min(aperture.x,aperture.y); s.extent=aperture/s.span;
    s.centre=centre; s.q=q; s.field=field; s.rotation=float2(1,0);
    GlassLoad load;
    load.contact=contact; load.contactWeight=pressure*hasContact; load.pressure=pressure;
    load.ior=ior; load.sag=sag; load.thickness=thickness; load.strength=strength;
    GlassMapping mapping;
    mapping.rowX=float3(uvScale.x,0,uvOrigin.x);
    mapping.rowY=float3(0,uvScale.y,uvOrigin.y);
    mapping.size=float2(1,1);
    GlassRays path=GlassTrace(s,load,mapping);
    Out o;
    o.pos=float4((centre+q*s.span)/viewport*float2(2,-2)+float2(-1,1),0,1);
    o.normal=path.normal;
    o.primary=float4(path.directUV,path.returnUV);
    o.secondary=float4(path.mirrorUV,path.touch);
    o.data=float4(path.backReflectance,path.pathLength,path.offset);
    o.rb=path.directUV.xyxy;
    [branch] if(dispersion>0 && strength>0){
        load.ior=max(1.,ior-dispersion);
        o.rb.xy=GlassTrace(s,load,mapping).directUV;
        load.ior=min(2.,ior+dispersion);
        o.rb.zw=GlassTrace(s,load,mapping).directUV;
    }
    return o;
}
// Symmetric sampling: preserve the ray centre under both minification and
// scattering. Integrate the footprint's major axis, mip-filter its minor axis.
float3 scatter(float2 uv,float2 dx,float2 dy,float2 film){
    float a=dx.x*dx.x+dy.x*dy.x+film.x*film.x;
    float b=dx.x*dx.y+dy.x*dy.y;
    float c=dx.y*dx.y+dy.y*dy.y+film.y*film.y;
    float disc=length(float2((a-c)*.5,b));
    float eigen=(a+c)*.5+disc;
    float major=sqrt(max(0.,eigen)),minor=sqrt(max(0.,(a+c)*.5-disc));
    float3 center=linearize(source.SampleLevel(filtered,uv,0).rgb);
    float weight=smoothstep(1.,2.,major/max(1.,minor));
    float3 area=0, strips=0;
    if(weight<1.) {
        float lod=log2(max(1.,minor*.5));
        float root=minor*major;
        float2x2 oval=float2x2(a+root,b,b,c+root)*(.5/sqrt(max(1.e-7,a+c+2.*root)));
        float3 mid=linearize(source.SampleLevel(filtered,uv,lod).rgb);
        [unroll] for(int k=0;k<4;k++){
            float2 d=mul(oval,float2(cos(k*.78539816),sin(k*.78539816)))/texels;
            area+=linearize(source.SampleLevel(filtered,uv+d,lod).rgb)+linearize(source.SampleLevel(filtered,uv-d,lod).rgb);
        }
        area=lerp(mid,area*.125,.75*smoothstep(1.,2.,major));
    }
    if(weight>0.) {
        float2 axis=normalize(a>c?float2(eigen-c,b):float2(b,eigen-a));
        float lod=log2(max(1.,max(minor,major*.125)));
        [unroll] for(int j=0;j<4;j++) {
            float2 d=axis*(major*.125*(j+.5))/texels;
            strips+=linearize(source.SampleLevel(filtered,uv+d,lod).rgb)+linearize(source.SampleLevel(filtered,uv-d,lod).rgb);
        }
        strips*=.125;
    }
    return major<=1. ? center:lerp(area,strips,weight);
}
float4 GlassPS(Out v):SV_TARGET {
    float2 p=v.pos.xy-centre;
    float2 uv=v.primary.xy;
    float2 dx=ddx(uv*texels), dy=ddy(uv*texels);
    float3 n=normalize(v.normal);
    float curvature=length(ddx(n))+length(ddy(n));
    float depth=depthAt(p);
    float aa=max(.5,.5*(abs(ddx(depth))+abs(ddy(depth))));
    float alpha=smoothstep(-aa,aa,depth);
    float3 ground=linearize(source.Sample(filtered,v.secondary.xy).rgb);
    float3 returned=linearize(source.Sample(filtered,v.primary.zw).rgb);
    clip(alpha-.00001);
    if(diagnostic==1) return float4((.5+.5*n)*alpha,alpha);
    if(diagnostic==2) return float4(saturate(float3(.5+v.data.zw,length(v.data.zw)))*alpha,alpha);
    if(diagnostic==3) {
        float m=length(v.data.zw);
        float code=min(65534.,floor(65535.*m/(1.+m)+.5));
        return float4(floor(code/256.)/255.,fmod(code,256.)/255.,v.data.x<1?1.:0.,1.);
    }
    float4 env=reading.Load(int3(0,0,0));
    float3 ambient=lerp(float3(.24,.24,.24),env.rgb,adaptive);
    float3 luma=float3(.2126,.7152,.0722);
    float y=dot(ambient,luma);
    float bright=y*y/(y*y+.0324);
    float activity=adaptive*env.a/(env.a+.18);
    float span=min(aperture.x,aperture.y);
    if(fallback>.5){
        // No texture available. Use a quiet, legible solid safety material.
        float response=rsqrt(1.+dot(v.secondary.zw,v.secondary.zw));
        float touchLight=hasContact*response*response*response*(.052*hover+.16*pressure);
        float specular=pow(saturate(dot(n.xy,key)),4.)*.21;
        return float4((float3(.18,.20,.23)+.055*dot(n.xy,key)+touchLight+specular)*alpha,alpha);
    }
    float2 film=roughness*v.data.y*span*n.z*texels*uvScale;
    float3 through=scatter(uv,dx,dy,film);
    if(dispersion>0 && strength>0){
        through.r=scatter(v.rb.xy,dx,dy,film).r;
        through.b=scatter(v.rb.zw,dx,dy,film).b;
    }
    float gain=exp2(adaptive*.24*bright*(1.-pressure));
    float3 body=through*gain/(1.+(gain-1.)*dot(through,luma));
    float absorb=(.009+adaptive*(.01+roughness*1.3))*v.data.y;
    body=lerp(body,lerp(ambient,.48.xxx,bright),1.-exp(-absorb));
    float cosine=saturate(n.z);
    float inside=sqrt(max(0.,1.-(1.-cosine*cosine)/(ior*ior)));
    float rs=(cosine-ior*inside)/max(cosine+ior*inside,1e-6);
    float rp=(ior*cosine-inside)/max(ior*cosine+inside,1e-6);
    float front=ior==1.?0.:saturate(.5*(rs*rs+rp*rp));
    float back=saturate(v.data.x);
    float direct=(1.-front)*(1.-back);
    float total=direct/max(1.-front*back,.000001);
    float rear=max(0.,1.-front-total);
    float3 r=reflect(float3(0,0,-1),n);
    float facing=dot(n.xy,key);
    float aligned=dot(r.xy,key);
    float lead=max(aligned,0.),fill=max(-aligned,0.);
    float keyPower=(.65+1.45*bright)*max(r.z,0.)*(lead*lead+.43*fill*fill);
    float side=max(0.,2.*facing*facing-dot(n.xy,n.xy))*(max(0.,facing)+.37*max(0.,-facing));
    float focus=1.+.65*saturate(curvature*span*.15);
    float3 sky=lerp(ambient,(.13+.28*bright).xxx,.72);
    float3 room=lerp(sky,ground,saturate(-r.z));
    float lamp=rsqrt(1.+dot(v.secondary.zw,v.secondary.zw));
    float glint=hasContact*lamp*lamp*lamp*(.34*hover+pressure*1.55);
    float strip=pow(saturate(1.-abs(r.z-.24)),6.)*(.34+1.9*max(0.,facing));
    float3 frontLight=room+keyPower*focus+side*focus*max(-r.z,0.)+strip*focus+glint;
    float3 rearLight=(sky+side*focus)*exp(-2.*absorb);
    float3 color=body*direct+returned*(total-direct)+reflection*(front*frontLight+rear*rearLight);
    return float4(encode(color)*alpha,alpha);
}
