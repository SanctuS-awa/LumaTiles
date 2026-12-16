// Atmospheric light and condensation act on reflected/transmitted radiance.
// Keep the glass solver, readback-free wallpaper and final type pass separate.
#include "Rain.hlsli"

// Bilinear interpolation of four seeded lattice values. Evaluate the corners
// together; slow moving clouds and mist need continuity across cell edges.
float weatherNoise(float2 q){
    float2 f=frac(q);
    f=f*f*(3.-2.*f);
    float4 n=dot(floor(q),float2(1.,113.))+float4(0,1,113,114)+17.*rainSeed;
    n=frac(n*.1031);
    n*=n+33.33;
    n=frac(n*(n+n));
    float2 rows=lerp(n.xz,n.yw,f.x);
    return lerp(rows.x,rows.y,f.y);
}

float horizonGlow(float day){
    return 4.*day*(1.-day);
}

float3 clearSky(float3 c,float2 p,float aspect,float day){
    // City sunrise enters from the left; sunset leaves on the right.
    // Even at the horizon the beam origin stays outside the glass.
    float t=rainTime*.23+rainSeed;
    float horizon=horizonGlow(day);
    float2 ray=p-float2(71.*aspect*solarArc,-154.+47.*solarArc*solarArc);
    float angle=ray.x/ray.y+.045*sin(t);
    float beams=weatherNoise(float2(angle*5.,t*.41))*.71+
                weatherNoise(float2(angle*18.-t*.18,t*.32+17.))*.29;
    float light=smoothstep(.20,.82,beams)*saturate(1.02-.0018*ray.y-.0008*abs(ray.x));
    float2 origin=ray-float2(0.,60.);
    float glare=exp2(-dot(origin,origin)*.00023);
    float3 tint=lerp(float3(.42,.62,1.),float3(1.,.72,.31),day);
    tint=lerp(tint,float3(1.,.47,.18),horizon);
    float3 sky=c*lerp(float3(.64,.74,.90),float3(1.,.99,.93),day);
    sky+=tint*((.16+.22*horizon)*glare+.14*light)*lerp(.48,1.,day);
    sky+=horizon*lerp(float3(.038,.020,.082),float3(.18,.046,.012),
                      saturate(.64-.0035*ray.y+.34*glare));
    // Each layer drifts at its own speed. Daylight resolves soft caustic
    // circles; at night the same air reveals cool pinpoints and star halos.
    [unroll] for(int i=0;i<2;++i){
        float pitch=i==0?36.:66.;
        float2 q=(p+float2(i*57.+t*(i==0?4.:8.),t*(i==0?7.:13.)))/pitch;
        float3 h=beadNoise(floor(q)+i*93.);
        float2 d=(frac(q)-.5-.71*(h.xy-.5))*pitch;
        float twinkle=.66+.34*sin(t*(1.+h.x)+h.z*21.);
        float r=length(d);
        float radius=lerp(.48+1.17*h.z,1.8+5.8*h.z,day)*(i==0?.64:1.);
        float lens=1.-smoothstep(.68*radius,radius+1.,r);
        float halo=exp2(-dot(d,d)*.076);
        float glimmer=.14*lens+.18*halo;
        float2 streak=exp2(-abs(d)*.57);
        glimmer+=(1.-day)*(1.-day)*(.85*lens+.39*dot(streak,exp2(-abs(d.yx)*2.8)));
        sky+=tint*glimmer*twinkle*smoothstep(.21,.81,frac(7.6*h.x+2.7*h.z));
    }
    return sky;
}

float cloudBank(float2 p,float layer){
    // Build a rolling silhouette from overlapping shallow domes. Evaluate
    // neighbors too, so changing cells leaves both the lip and shade intact.
    float pitch=58.+16.*layer;
    float2 q=p/float2(1.,.77);
    float lane=floor(q.x/pitch);
    float bank=1000.;
    [unroll] for(int j=-1;j<=1;++j){
        float cell=lane+j;
        float3 h=beadNoise(float2(cell,layer+5.));
        float2 origin=float2((cell+.35+.3*h.x)*pitch,7.+28.*h.y);
        float dome=length(q-origin)-pitch*(.56+.26*h.z);
        float overlap=max(0.,13.-abs(dome-bank));
        bank=min(dome,bank)-overlap*overlap/52.;
    }
    return bank;
}

float3 cloudSky(float3 c,float2 p,float day,float storm){
    // Two banks of rounded cloud heads with different depth, advection and
    // contours. The sun catches the upper rim; the lee side stays in shade.
    float t=rainTime*(2.25+storm*1.85);
    float2 q=p-float2(t,0.);
    float folds=weatherNoise(q/float2(56.,31.));
    float wisps=weatherNoise((q-float2(.56*t,0.))/float2(21.,16.));
    float vapor=.74*folds+.26*wisps;
    float3 cloud=c*lerp(float3(.67,.76,.87),float3(.49,.55,.69),storm);
    float3 silver=lerp(float3(.19,.30,.51),float3(.67,.78,.88),day);
    float backlight=horizonGlow(day)*saturate(.55+solarArc*p.x*.005)*(1.-.6*storm);
    silver=lerp(silver,float3(1.,.54,.24),backlight);
    [unroll] for(int i=0;i<2;++i){
        float2 lane=p-float2(t*(i==0?.68:1.25)+37.*i,i==0?-29.:35.);
        float bank=cloudBank(lane,float(i))+12.*(vapor-.5);
        float under=1.-smoothstep(-3.,47.,lane.y);
        float veil=(1.-smoothstep(-9.,9.,bank))*under;
        float rim=exp2(-bank*bank*.011)*under;
        float lighting=(.17*veil+(.078+.16*backlight)*rim)*(.54+.94*vapor);
        cloud=cloud*(1.-.26*veil)+silver*lighting*(1.-.56*storm);
    }
    return cloud+silver*.071*vapor;
}

// Fall and wind depend on the depth layer. All motion is continuous in
// card coordinates, including when a flake drifts across a cell boundary.
float3 snowSky(float3 c,float2 p,float edge,float amount,float day){
    float t=rainTime;
    float snow=0.,shade=0.;
    [unroll] for(int i=0;i<3;++i){
        float l=float(i);
        float pitch=15.+12.*l;
        float wind=3.7*sin(.49*t+l)+2.2*sin(.07*p.y+.53*t+l);
        float2 q=(p-float2((4.+l)*t+wind,(11.+l*7.)*t))/pitch+float2(l*7.,l*53.);
        float3 h=beadNoise(floor(q)+29.);
        float2 d=(frac(q)-.5-.58*(h.xy-.5))*pitch;
        float spin=t*(.37+.08*h.y)+h.x*12.;
        d.x+=.077*pitch*sin(spin*1.25);
        float r=length(d);
        float size=(.63+.46*l)*(.77+.71*h.z);
        float gate=saturate((.14+.76*amount-h.z)*6.);
        float flake=1.-smoothstep(size*.43,size+.48,r);
        if(i==2){
            // Fold the three diameters of a six-armed crystal. Only the
            // nearest layer is large enough to resolve the separate arms.
            float2 axis=float2(cos(spin),sin(spin));
            float2 local=abs(float2(dot(d,axis),dot(d,float2(-axis.y,axis.x))));
            float arm=min(local.x,abs(.5*local.x-.8660254*local.y));
            float branches=(1.-smoothstep(.12,.85,arm))*(1.-smoothstep(size*1.5,size*2.25,r));
            flake=max(flake*.6,branches);
        }
        snow+=gate*flake*(.29+.25*l);
        shade+=gate*(1.-smoothstep(size*.61,size*2.2+.5,r));
    }
    float3 white=lerp(float3(.55,.72,1.),float3(.85,.94,1.),day);
    float3 sky=c*float3(.88,.94,.99)+white*.018;
    sky=lerp(sky*(1.-.18*saturate(shade)),white,saturate(snow));
    // Near freezing, water beads gather at the upper lip. Each lane
    // releases independently. Impact at the foot opens a wet channel in
    // the powder, then fresh flakes cover it as the water drains.
    float thaw=saturate(rainAmount),runoff=0.;
    [branch] if(thaw>0.){
        float lane=floor(p.x/31.);
        float3 h=beadNoise(float2(lane,89.));
        float phase=frac(t*(.085+.051*h.y)+h.x);
        float falling=saturate((phase-.35)/.32);
        float y=-78.+156.*falling*falling;
        float x=p.x-(lane+.33+.34*h.z)*31.+1.45*sin(.083*p.y+h.x*6.);
        float path=exp2(-x*x*.065);
        float pool=smoothstep(.62,.71,phase)*(1.-smoothstep(.75,1.,phase));
        runoff=thaw*pool*path;
        float radius=(1.5+1.3*h.y)*smoothstep(0.,.35,phase)*(1.-smoothstep(.65,.71,phase));
        float2 d=float2(x,(p.y-y)/(1.+.65*falling));
        float bead=(1.-smoothstep(radius-.4,radius+.4,length(d)))*saturate(radius*2.);
        float film=path*smoothstep(0.,5.,y-p.y)*(1.-smoothstep(5.,44.,y-p.y))*falling;
        float2 gleam=d+float2(.41,.53)*radius;
        sky+=thaw*(white*(.095*film+.76*bead*exp2(-dot(gleam,gleam)))-sky*(.18*bead));
    }
    [branch] if(p.y>49. && edge<24.){
        // Sample the actual curved lip, not the rectangular card bounds.
        float drifts=weatherNoise(float2(p.x*.031,7.1))+.36*weatherNoise(float2(p.x*.14,4.6));
        float grains=beadNoise(floor(p*1.25)).z;
        float deposit=1.6+6.8*drifts+.62*sin(t*.71+p.x*.072);
        float height=2.5+(amount*deposit+1.2*grains)*(1.-.52*thaw)-3.5*runoff;
        float lip=smoothstep(49.,78.,p.y)*smoothstep(.8,3.2,edge);
        float powder=lip*(1.-smoothstep(height-1.,height+.55,edge));
        float crust=exp2(-.72*(height-edge)*(height-edge));
        float melt=thaw*lip*exp2(-.34*(height+1.5-edge)*(height+1.5-edge));
        sky=lerp(sky,white*(.75+.14*grains+.17*crust),(.95-.25*thaw)*powder);
        sky+=white*(.12+.16*grains+.32*runoff)*melt;
    }
    return sky;
}

// Interpolate a broken bolt along its length. A fork starts on the parent
// path, with the fine and coarse displacements evaluated at the same point.
float boltBend(float y,float seed){
    float2 q=y*float2(.077,.29);
    float2 a=floor(q);
    float2 f=frac(q);
    float4 k=frac((a.xxyy+float4(0,1,31,32)+seed)*.1031);
    k*=k+33.33;
    k=frac(k*(k+k));
    return dot(lerp(k.xz,k.yw,f)-.5,float2(14.,4.));
}

float boltGlow(float x,float y,float length,float size){
    float life=saturate(1.-y/length);
    float fade=smoothstep(0.,.23,life)*step(0.,y);
    float w=.4+size*life;
    return fade*(.67*exp2(-2.2*abs(x)/w)+.18*exp2(-.20*abs(x)));
}

float3 stormLight(float3 c,float2 p,float aspect){
    // One low-energy, local bloom every 12 seconds. Peak at 3.4 seconds.
    // No abrupt white frame, rapid flashes or secondary strobe.
    float epoch=floor(rainTime/12.);
    float phase=rainTime-epoch*12.;
    float pulse=smoothstep(2.91,3.4,phase)*(1.-smoothstep(3.4,4.22,phase));
    float afterglow=smoothstep(2.45,3.4,phase)*(1.-smoothstep(3.4,5.55,phase));
    [branch] if(afterglow>0.){
        float seed=rainSeed+epoch*13.;
        float3 h=beadNoise(float2(epoch,12.31));
        float x=p.x-(h.x-.5)*74.*aspect;
        float y=p.y+84.;
        float slope=.25*(h.y<.5?1.:-1.);
        float main=x-y*slope-boltBend(y,seed);
        float lum=boltGlow(main,y,148.,1.5);
        [unroll] for(int i=0;i<3;++i){
            float start=24.+i*28.+7.*h.z;
            float sx=slope*start+boltBend(start,seed);
            float dy=y-start;
            float side=(i==1?1.:-1.)*sign(slope);
            float forkSeed=seed+41.*(i+1.);
            float fork=x-sx-dy*(slope+side*.67)-
                       .67*(boltBend(dy,forkSeed)-boltBend(0.,forkSeed));
            lum+=.66*boltGlow(fork,dy,62.-7.*i,.73);
        }
        // A single descending leader illuminates the nearby vapor.
        // Let only the soft cloud reflection linger after it fades.
        float leader=1.-smoothstep(0.,28.,y-170.*smoothstep(2.92,3.35,phase));
        float vapor=weatherNoise(p/float2(23.,13.)+epoch);
        float bloom=exp2(-.00042*(main*main+.22*y*y))*(.58+.75*vapor);
        c+=float3(.42,.55,.88)*(.86*lum*leader*pulse+.16*bloom*afterglow);
    }
    return c;
}

float3 mistedGlass(float3 c,float2 pixel,float2 p,float day){
    float t=rainTime;
    float2 drift=float2(t*1.85,2.6*sin(t*.34));
    float cloud=weatherNoise((p-drift)/float2(57.,22.));
    float dew=weatherNoise((p+drift*.59)/float2(22.,9.));
    float grain=beadNoise(floor(p*1.57)).x;
    float clear=saturate(fogClearance(pixel));
    // Wiped glass recovers the original optical pass. A restrained wet lip
    // follows the clearing, then draws back into the surrounding vapor.
    float boundary=4.*clear*(1.-clear);
    float mist=saturate((1.-clear)+boundary*(dew-.5)*.46);
    float2 cell=p/5.1;
    float3 h=beadNoise(floor(cell)+13.);
    float2 d=(frac(cell)-.5-.62*(h.xy-.5))*5.1;
    float bead=(1.-smoothstep(.14,.91,length(d)))*smoothstep(.52,.96,h.z);
    float film=.19+.20*cloud+.10*dew+.07*grain;
    float3 vapor=lerp(float3(.26,.36,.50),float3(.49,.61,.70),day);
    float3 fog=lerp(c,vapor*(.82+.32*cloud),film*mist);
    return fog+vapor*((.082*bead-.02)*mist+boundary*(.065+.42*bead));
}

float3 atmosphereGlass(float3 linearColor,float2 pixel){
    // A frame with only rainAmount uses the original precipitation path.
    bool legacy=weatherKind<.5;
    float amount=saturate(legacy?rainAmount:weatherStrength);
    float3 color=linearColor;
    [branch] if(amount>0. && fallback<.5 && highContrast<.5){
        float scale=168./aperture.y;
        float2 p=(pixel-centre)*scale;
        float aspect=aperture.x/aperture.y;
        float edge=depthAt(pixel-centre)*scale;
        float3 light=linearColor;
        [branch] if(weatherKind==1.){
            light=clearSky(light,p,aspect,weatherDay);
        }else [branch] if(weatherKind==4.){
            light=snowSky(light,p,edge,amount,weatherDay);
        }else [branch] if(weatherKind==6.){
            light=mistedGlass(light,pixel,p,weatherDay);
        }else{
            bool storm=weatherKind==5.;
            [branch] if(storm || weatherKind==2.)
                light=cloudSky(light,p,weatherDay,storm?1.:0.);
            else if(!legacy)
                light*=lerp(float3(.68,.76,.93),float3(1.,1.,1.),weatherDay);
            [branch] if(storm)light=stormLight(light,p,aspect);
            [branch] if(weatherKind!=2.)light=applyDrops(light,pixel,max(amount,rainAmount));
        }
        color=lerp(linearColor,light,legacy?1.:smoothstep(.4,3.,edge)*sqrt(amount));
    }
    return color;
}
