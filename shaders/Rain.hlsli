// Rain lives on the outer surface, before DirectWrite and weather symbols.
// The pattern is generated in card coordinates. Only a wet pixel needs an
// extra sample from the current wallpaper.
float3 beadNoise(float2 tile) {
    float3 p=frac(float3(tile.xyx)*float3(.1031,.11369,.13787)+rainSeed*.037);
    p+=dot(p,p.yzx+19.19);
    return frac((p.xxy+p.yzz)*p.zyx);
}

// Join two bead profiles before computing the optical normal. This keeps
// one connected meniscus while a small pinned drop is picked up or shed.
float4 joinDrops(float4 a,float4 b,float width) {
    float w=saturate(.5+.5*(b.z-a.z)/width);
    float4 joined=lerp(b,a,w);
    joined.z-=width*w*(1.-w);
    return joined;
}

float3 applyDrops(float3 linearColor,float2 pixel,float amount) {
    float3 base=linearColor;
    float2 p=(pixel-centre)*168./aperture.y;
    float edge=smoothstep(3.,14.,depthAt(pixel-centre)*168./aperture.y);
    float2 normal=0.;
    float lens=0., wet=0.;
    [unroll] for(int layer=0;layer<3;++layer) {
        // Tiny drops cling to the surface. Larger drops gather, accelerate
        // down staggered lanes and leave a narrowing film behind them.
        bool fixedDrop=layer==0;
        float2 cell=fixedDrop?float2(13.,15.):(layer==1?float2(24.,76.):float2(35.,104.));
        float2 q=p+float2(11.,61.)*layer;
        float lane=floor(q.x/cell.x);
        float3 flow=beadNoise(float2(lane,layer+71.));
        float t=rainTime*(.085+.102*flow.x+.074*amount)+flow.y;
        float phase=frac(t);
        // Surface tension holds the head until enough water has joined.
        // Travel and its derivative agree at successive lane boundaries.
        float falling=saturate((phase-.30)/.70);
        float travel=fixedDrop?0.:floor(t)+falling*falling*(3.-2.*falling);
        q.y+=(flow.z-travel)*cell.y;
        float2 tile=floor(q/cell);
        float3 h=beadNoise(tile+layer*37.);
        float2 d=frac(q/cell)-.5;
        d.x-=(h.x-.5)*(fixedDrop?.65:.40);
        d.y-=fixedDrop?(h.y-.5)*.58:.16+(h.y-.5)*.14;
        d*=cell;
        float cycle=frac(t*.64+h.z);
        float growth=fixedDrop?smoothstep(0.,.24,cycle)*(1.-smoothstep(.72,1.,cycle)):1.;
        float radius=(fixedDrop?.78+h.y*.82:2.06+1.75*h.z)*(.78+.32*amount)*growth;
        float density=fixedDrop?.20+.42*amount:.25+.73*amount;
        // Keep size independent from the density cutoff in light drizzle.
        float gate=saturate((density-frac(6.73*h.y+h.z))*10.)*growth;
        float speed=falling*(1.-falling)*4.;
        // Follow a curved path in glass coordinates. The trail lines up
        // with the positions occupied by the bead in previous frames.
        if(!fixedDrop){
            d.x+=1.18*sin(p.y*.101+flow.z*6.283)+.49*sin(p.y*.26+h.x*6.283);
        }
        float4 shape=float4(d,length(d)-radius,radius);
        if(!fixedDrop){
            float trail=saturate(1.+d.y/(cell.y*.47))*saturate(-d.y)*speed*gate;
            float path=1.-smoothstep(.12,1.50,abs(d.x));
            wet*=1.-trail*(1.-smoothstep(.5*radius,1.18*radius,abs(d.x)));
            base+=edge*trail*path*(.046+.037*d.x);
            // Draw a feeder into the stationary head. Approximate volume
            // transfer with complementary radius envelopes. The merged
            // drop then sheds a little of its water in the trailing film.
            float gather=smoothstep(.07,.30,phase);
            float joined=smoothstep(.13,.31,phase);
            float feedSize=.71*radius*smoothstep(.0,.09,phase)*(1.-joined);
            float side=h.x<.5?-1.:1.;
            float2 feed=d-float2(side*1.21,-1.78)*radius*(1.-gather);
            float headSize=radius*(.85+.15*joined*(1.-smoothstep(.61,1.,phase)));
            float2 head=d/float2(1.+.055*joined*(1.-falling),1.+speed*.43);
            shape=float4(head,length(head)-headSize,headSize);
            [branch] if(phase<.31){
                float dist=length(feed)-feedSize+1.25*(1.-saturate(feedSize*2.));
                shape=joinDrops(shape,float4(feed,dist,feedSize),1.3);
            }
            // Small drops stay pinned to the glass, not the moving cell.
            // Only the ones touched by the head are drawn into the stream.
            float cycleY=p.y*.091+flow.y;
            float seed=frac(floor(cycleY)*.618+h.y);
            float2 satellite=float2(d.x+(seed-.5)*4.6,(frac(cycleY)-.5)/.091);
            float tiny=.66+.68*frac(seed*3.7);
            float retained=smoothstep(-2.,2.,d.y)*(1.-smoothstep(10.,19.,d.y));
            float dropSize=tiny*retained;
            shape=joinDrops(shape,
                            float4(satellite,length(satellite)-dropSize+1.5*(1.-retained),dropSize),
                            1.6);
        }
        float2 n=shape.xy/max(.45,shape.w);
        float mask=(1.-smoothstep(-.5,.5,shape.z))*gate;
        if(mask>wet) {
            normal=n;
            wet=mask;
            lens=shape.w;
        }
    }
    [branch] if(wet*edge>=.001) {
        float2 samplePos=pixel-normal*lens*2.6*aperture.y/168.;
        float3 detail=linearize(source.SampleLevel(filtered,screenUV(samplePos),.6).rgb);
        float rim=smoothstep(.48,1.,length(normal));
        float2 glint=normal-key*.54;
        float shine=exp2(-17.*dot(glint,glint));
        float3 drop=lerp(base,detail,.41)*(.96-.48*rim)+.73*shine+
            float3(.21,.25,.30)*rim*saturate(-dot(normal,key));
        base=lerp(base,drop,.83*wet*edge);
    }
    return base;
}

float3 rainGlass(float3 linearColor,float2 pixel) {
    float3 color=linearColor;
    [branch] if(rainAmount>0. && fallback<.5 && highContrast<.5)
        color=applyDrops(linearColor,pixel,rainAmount);
    return color;
}
