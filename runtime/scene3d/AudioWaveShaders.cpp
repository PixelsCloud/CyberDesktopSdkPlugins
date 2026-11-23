#include "runtime/scene3d/AudioWaveRenderer.h"

namespace cd::scene3d {
const char* audioWaveShaderSource() {
    return R"hlsl(
cbuffer WaveFrame {
    float4x4 viewProjection;
    float4 viewport;
    float4 parameters;
    float4 appearance;
    float4 primaryColor;
    float4 secondaryColor;
    float4 music;
    float4 optics;
    float4 gradient;
    float4 palette;
    float4 history[1024];
    float4 envelopes[64];
};
cbuffer WaveDraw { float4 drawParameters; };
Texture2D<float4> sourceTexture;
Texture2D<float4> bloomTexture;
SamplerState sourceTexture_sampler;
SamplerState bloomTexture_sampler;
static const float PI=3.14159265359;
float hash(float n) { uint v=(uint)n;v^=v>>16;v*=0x7feb352d;v^=v>>15;v*=0x846ca68b;v^=v>>16;return (v&0xffffff)/16777216.0; }
uint historyRow(uint ring) {return ((uint)parameters.z+64-min(ring,63))%64;}
float4 signalAt(uint ring) {return envelopes[historyRow(ring)];}
float crestStrength(uint row,float beat) {
    float ridge=cos(row*PI/16);
    ridge*=ridge;
    ridge*=ridge;
    return max(beat,.62*ridge*ridge);
}
float spectrum(uint ring,float angle) {
    uint row=historyRow(ring);
    float t=.5+.5*cos(angle+.27*sin(angle*2+hash(row)*4));
    float bin=t*61+1;
    uint lo=(uint)bin,hi=min(lo+1,62);
    return lerp(history[row*16+lo/4][lo%4],history[row*16+hi/4][hi%4],frac(bin));
}
float3 location(uint ring,float angle) {
    float u=(ring+viewport.w)/64;
    float4 s=signalAt(ring);
    float wave=spectrum(ring,angle);
    float seed=hash(historyRow(ring)+11)*6.28;
    float flutter=sin(angle*17+seed+parameters.x*.4)*.018*s.z;
    float radius=.028+.38*pow(s.x,1.4)+.20*pow(s.z,1.4)+.12*s.w+
                 (parameters.y<.5 ? .25 : .48)*pow(wave,1.8)*appearance.z+.70*s.y+flutter;
    radius=min(radius,1.48);
    angle+=.075*sin(parameters.x*.5+u*8)*s.z+(parameters.y<.5 ? .035 : .10)*wave*sin(angle*5+seed);
    if(parameters.y<.5) {
        float growth=(1-exp(-u*7))*(.52+.48*u);
        float tail=1-.24*smoothstep(.84,1,u);
        radius*=growth*tail*(.34+.66*crestStrength(historyRow(ring),s.y));
        return float3(-optics.z*.5+optics.z*u+.055*wave*sin(angle*3+seed),cos(angle)*radius,sin(angle)*radius);
    }
    if(parameters.y<1.5) {
        radius=(.32+radius)*(1-.42*u);
        float tilt=u*.9+.14*sin(parameters.x*.3)*s.z;
        float3 p=float3(cos(angle)*radius,sin(angle)*radius,(u-.5)*.7);
        return float3(p.x,p.y*cos(tilt)-p.z*sin(tilt),p.y*sin(tilt)+p.z*cos(tilt));
    }
    float a=angle+u*PI*6;
    radius*=.55;
    return float3(.7*sin(u*PI*2)+cos(a)*radius,-1.9+3.8*u,sin(a)*radius);
}
struct Vertex {
    float4 position:SV_Position;
    float2 uv:TEXCOORD0;
    float4 color:COLOR0;
    nointerpolation float kind:TEXCOORD1;
};
Vertex hiddenVertex(float kind) {
    Vertex o;o.position=float4(0,0,-1,1);o.uv=0;o.color=0;o.kind=kind;return o;
}
bool clipNear(inout float4 a,inout float4 b) {
    const float nearZ=.0001;
    if(a.z<nearZ && b.z<nearZ) return false;
    if(a.z<nearZ) a=lerp(a,b,saturate((nearZ-a.z)/(b.z-a.z)));
    if(b.z<nearZ) b=lerp(b,a,saturate((nearZ-b.z)/(a.z-b.z)));
    return a.w>.0001 && b.w>.0001;
}
// Each swimmer is a chain of oriented, independently shaded membrane discs.
float3 swimmerSpine(float u, float body, float t) {
    float a = u * 5.8 + body * 2.3 - t;
    return float3((u-.5)*3.3 + .7*sin(a + t*.47) + (body-1)*.46,
                  .12 + (body-1)*.52 + .54*sin(a) + .16*cos(2*a+t*.32),
                  .72*cos(a*.89+body) + .38*sin(u*4+t*.71));
}
Vertex membraneVS(float2 corner, uint instance) {
    uint slices = (uint)drawParameters.y;
    float u = float(instance % slices)/(slices-1);
    float body = float(instance / slices);
    // Sample in continuous history time so advancing the ring buffer cannot
    // jump a fin from one pose to the next. The head responds to the live stroke.
    float delay = u*4.2 + body*.25;
    float age = max(0, delay - viewport.w);
    uint row = (uint)age;
    float4 sound = lerp(signalAt(row), signalAt(row+1), frac(age));
    sound = lerp(music, sound, smoothstep(0,1.35,delay));
    float stroke = sound.y * appearance.z;
    float t = parameters.x*.38;
    float3 p = swimmerSpine(u,body,t);
    float3 tangent = normalize(swimmerSpine(u+.002,body,t)-p);
    float bend = sin(u*4.6 + body*.75 - .45*t);
    p += stroke*float3(.24*(1-u), .32*bend, .22*cos(u*4.6+body*.75));
    // Keep the fin basis continuous even where the spine swims straight up.
    float lean = -.44*tangent.y + .23*sin(u*7-t+body) + .52*stroke*bend;
    float3 fin = normalize(float3(lean,1,.25*tangent.z));
    float3 side = normalize(cross(fin,float3(1,0,.48*tangent.z)));
    float phase = u*7.4 - t*1.35 + 1.9*body;
    float lobe = pow(.5+.5*cos(phase),2.6);
    float end = pow(saturate(sin(PI*u)),.60);
    float span = (.035 + end*(.15 + .53*lobe)) *
                 (1 + appearance.z*(.23*sound.x+.12*sound.z) + .40*stroke);
    p += span*(corner.y*fin + corner.x*(.28*side+.025*tangent));
    Vertex o;
    o.position = mul(viewProjection,float4(p,1));
    o.uv = corner;
    o.kind = 7;
    o.color = float4(u,body,(.25+.31*lobe),phase);
    return o;
}
Vertex waveVS(uint vertex:SV_VertexID,uint instance:SV_InstanceID) {
    float2 corners[6]={float2(-1,-1),float2(-1,1),float2(1,-1),float2(1,-1),float2(-1,1),float2(1,1)};
    float2 corner=corners[vertex];
    if(parameters.y>2.5) return membraneVS(corner,instance);
    uint sectors=(uint)parameters.w;
    float kind=drawParameters.x;
    uint steps=kind==1 ? sectors/2 : kind==4 ? 8 : kind==2 ? 16 : sectors;
    uint ring=min(instance/steps,63);
    uint id=historyRow(ring)*steps+instance%steps;
    float angle=(instance%steps)*2*PI/steps;
    if(parameters.y<.5 && kind==1) angle+=(hash(id+223)-.5)*2*PI/steps;
    float4 s=signalAt(ring);
    float wave=spectrum(ring,angle);
    float3 p=location(ring,angle);
    float4 clip=mul(viewProjection,float4(p,1));
    float fade=1-smoothstep(parameters.y<.5 ? .93 : .82,1,(ring+viewport.w)/64);
    float energy=.18+.58*wave+.7*s.y;
    float alpha=fade*energy;
    float3 color=lerp(primaryColor.rgb,secondaryColor.rgb,saturate(hash(id)*.35+wave*.4));
    color=lerp(color,float3(1,1,1),saturate(wave*.45+s.y*.55));
    bool tunnel=parameters.y<.5;
    float crest=crestStrength(historyRow(ring),s.y);
    float u=(ring+viewport.w)/64;
    // Slowly twisting patches follow the surface; stable seeds travel with each wave.
    float patch=.5+.32*cos(angle*3+u*5)+.18*sin(angle*7-u*9);
    float cluster=smoothstep(.18,.78,patch);
    float perspective=clamp(optics.w/max(.12,clip.w),.35,1.9);
    if(tunnel) {
        alpha*=lerp(.48,1.12,saturate(perspective-.35));
        color=lerp(primaryColor.rgb*.72,secondaryColor.rgb,.30+.25*cos(angle+u*5));
        color*=lerp(float3(.54,.74,1),1,saturate(perspective-.35));
        color=lerp(color,1,saturate(.08+crest*.32+cluster*.20));
    }
    // Retain short arcs at the rim. Reuse the remaining line instances for
    // grain in the wavefront, without an extra draw or particle buffer.
    bool grain=tunnel && kind==0 && (patch<.76 || crest<.40);
    if((kind==0 && !grain) || kind==2 || kind==5) {
        float3 next=kind==2 ? location(min(ring+1,63),angle) : location(ring,angle+2*PI/sectors);
        if(kind==5) {
            p=float3(-optics.z*.5-.75,0,0);next=float3(-optics.z*.5,0,0);
            alpha=parameters.y<.5 ? .10+.5*music.x : 0;
            clip=mul(viewProjection,float4(p,1));
        }
        if(tunnel && kind==0) {
            // Leave airy gaps between luminous fragments instead of outlining every slice.
            alpha*=(.012+.56*crest*crest)*(.08+.92*cluster);
        }
        if(tunnel && kind==2) {
            // Longitudinal filaments bind the wavefronts around the central beam.
            float strand=.13+.33*hash(instance%steps);
            p.yz*=strand;
            next.yz*=strand;
            clip=mul(viewProjection,float4(p,1));
            alpha*=1.45;
        }
        float4 end=mul(viewProjection,float4(next,1));
        if(!clipNear(clip,end)) return hiddenVertex(kind);
        float2 delta=(end.xy/end.w-clip.xy/clip.w)*viewport.xy;
        float2 normal=normalize(float2(-delta.y,delta.x)+float2(.00001,0));
        clip=lerp(clip,end,corner.x*.5+.5);
        clip.xy+=normal*corner.y*viewport.z*optics.x/viewport.xy*clip.w;
        alpha*=kind==2 ? .09 : .65;
    } else {
        float jitter=hash(id+17);
        float3 displacement=float3(hash(id+41)-.5,hash(id+71)-.5,hash(id+91)-.5);
        bool mote=tunnel && kind==4 && instance%8==0;
        if(grain) {
            p.x+=displacement.x*optics.z/64;
            p.yz*=.89+.14*jitter;
            alpha*=(.32+2.1*crest)*(.28+cluster);
        } else if(mote) {
            // Fixed world-space motes acquire parallax from the camera alone.
            p=float3((hash(instance+151)-.5)*optics.z,
                     (hash(instance+157)-.5)*3.8,(hash(instance+163)-.5)*4.4);
        } else if(tunnel && kind==1) {
            // Split the same particle budget between a granular shell and a tapered core.
            float layer=hash(id+107);
            p.yz*=layer<.28 ? .12+.38*jitter : .87+.16*jitter;
            p.x+=displacement.x*optics.z/64;
            alpha*=layer<.28 ? .69 : (.85+3.4*crest)*(.30+cluster);
        } else if(tunnel && kind==4) {
            p.yz*=1+.35*jitter;
            p+=displacement*(.09+.08*crest);
            alpha*=.65+cluster;
        } else {
            p+=displacement*(kind==4 ? .10+s.y*.16 : .018+wave*.035);
        }
        clip=mul(viewProjection,float4(p,1));
        if(clip.z<.0001 || clip.w<.0001) return hiddenVertex(kind);
        float size=appearance.x*viewport.z*(kind==4 ? 2.0+jitter*2.4 : .55+jitter*.55);
        if(tunnel) {
            size*=clamp(perspective,.67,1.55)*(kind==4 ? .80 : 1.80);
        }
        if(mote) {
            size=appearance.x*viewport.z*(1.0+1.9*hash(instance+137))*clamp(optics.w/clip.w,.55,1.6);
        }
        float a=parameters.x*(.35+jitter)+jitter*6.28;
        float2 rotated=kind==4 && !mote ? float2(corner.x*cos(a)-corner.y*sin(a),corner.x*sin(a)+corner.y*cos(a)) : corner;
        clip.xy+=rotated*size/viewport.xy*clip.w;
        alpha*=kind==4 ? .8*step(tunnel ? .78 : .45,jitter)*saturate(wave+s.x+s.y) : .7;
        if(mote) {
            alpha=.15+.18*hash(instance+171);
            color=primaryColor.rgb;
        }
    }
    if(kind==3) {
        float3 core=parameters.y<.5 ? float3(-optics.z*.5,0,0) : float3(0,-1.9,0);
        clip=mul(viewProjection,float4(core,1));
        if(clip.z<.0001 || clip.w<.0001) return hiddenVertex(kind);
        clip.xy+=corner*(7+music.x*5)*viewport.z/viewport.xy*clip.w;
        alpha=parameters.y>.5 && parameters.y<1.5 ? 0 : 3.0;
        color=float3(.45,.7,1);
    }
    if(gradient.w>.5) {
        // A continuous band travels along the history rings and wraps around their circumference.
        float phase=kind==3 || kind==5 ? 0 : u*5.4+.85*cos(angle);
        float t=.5-.5*cos(phase-parameters.x*.42);
        float3 tint=lerp(lerp(primaryColor.rgb,secondaryColor.rgb,saturate(2*t)),
                         gradient.rgb,saturate(2*t-1));
        if(palette.y>.5) {
            float hue=palette.x+(kind==3 || kind==5 ? 0 : .78*u+.16*cos(angle));
            float3 ramp=saturate(abs(frac(hue+float3(0,2./3.,1./3.))*6-3)-1);
            tint=.30+.70*ramp;
        }
        color=lerp(tint,1,saturate(.08+.18*wave+.17*s.y));
    }
    Vertex o;o.position=clip;o.uv=corner;o.color=float4(color,alpha);
    o.kind=grain ? 1 : tunnel && kind==4 ? 6 : kind;
    return o;
}
float cloudNoise(float2 p) {
    float2 cell=floor(p), f=frac(p);
    f=f*f*(3-2*f);
    uint base=(uint)(int(cell.x)*157 + int(cell.y)*313 + 1048576);
    return lerp(lerp(hash(base),hash(base+157),f.x),
                lerp(hash(base+313),hash(base+470),f.x),f.y);
}
float4 membranePS(Vertex i) {
    float r=dot(i.uv,i.uv);
    float aa=max(.002,fwidth(r));
    float cover=saturate((1-r)/aa+.5);
    if(cover<=0) discard;
    float u=i.color.x, body=i.color.y;
    float2 uv=i.uv + float2(2.2*u + .065*parameters.x,body*3.7);
    float footprint=max(length(ddx(uv)),length(ddy(uv)));
    float fine=1-smoothstep(.35,1.4,footprint*17);
    float cloud=.57*cloudNoise(uv*3)+.29*cloudNoise(uv*7)+.14*lerp(.5,cloudNoise(uv*17),fine);
    float vein=pow(saturate(1-5*abs(cloud-.56)),4);
    float rim=exp(-14*abs(1-r));
    float flare=pow(saturate(.5+.5*cos(i.color.w+.8*i.uv.y)),12)*i.color.z;
    float3 blue=float3(.048,.025,.49);
    if (gradient.w>.5) {
        float3 tint=palette.y>.5 ? lerp(float3(.12,.06,.78),float3(.09,.24,.95),
                         .5+.5*sin(6.28*(palette.x+u))) : lerp(primaryColor.rgb,gradient.rgb,u);
        blue=lerp(blue,tint,.40);
    }
    float stars=pow(cloudNoise(uv*54),22)*smoothstep(.3,.7,cloud)*(1-smoothstep(.35,1.25,footprint*54));
    float3 light=blue*(.14+.55*cloud+.54*vein) +
                 float3(.45,.62,1)*(rim*.28+vein*.10+stars*2.2) +
                 float3(.85,.94,1)*flare*(.48+1.25*vein);
    return float4(cover*light*.80,cover);
}
float4 wavePS(Vertex i):SV_Target {
    if(i.kind==7) return membranePS(i);
    float shape;
    if(i.kind==0 || i.kind==2 || i.kind==5) {
        shape=exp(-i.uv.y*i.uv.y*5);
    } else if(i.kind==6) {
        float2 a=abs(i.uv);
        float r=dot(a,a);
        shape=exp(-10*r)+.42*exp(-12*min(a.x,a.y)-3*max(a.x,a.y));
    } else if(i.kind==4) {
        float edge=abs(abs(i.uv.x)+abs(i.uv.y)-.85);
        shape=exp(-edge*edge*80)*saturate((1-dot(i.uv,i.uv))*5);
    } else {
        float r=dot(i.uv,i.uv);
        shape=exp(-r*(i.kind==3 ? 8 : 14))*saturate((1-r)*5);
    }
    // Radiance accumulates in a bounded HDR target, then is tone-mapped once.
    return float4(i.color.rgb*i.color.a*shape*3.5,0);
}
struct ScreenVertex {float4 position:SV_Position;float2 uv:TEXCOORD0;};
ScreenVertex fullVS(uint id:SV_VertexID) {
    ScreenVertex o;
    float2 p=float2((id<<1)&2,id&2);
    o.position=float4(p*float2(2,-2)+float2(-1,1),0,1);o.uv=p;return o;
}
// The alpha channel of the creature HDR surface counts membrane coverage.
// Limit overlap gain for both the sharp image and the first bloom pass.
float3 membraneRadiance(float4 sampleColor) {
    return sampleColor.rgb / (1+.52*max(0,sampleColor.a-1));
}
float4 blurPS(ScreenVertex i):SV_Target {
    float2 step=drawParameters.yz;
    float4 c=sourceTexture.Sample(sourceTexture_sampler,i.uv)*.227027;
    c+=(sourceTexture.Sample(sourceTexture_sampler,i.uv+step*1.384615)+sourceTexture.Sample(sourceTexture_sampler,i.uv-step*1.384615))*.316216;
    c+=(sourceTexture.Sample(sourceTexture_sampler,i.uv+step*3.230769)+sourceTexture.Sample(sourceTexture_sampler,i.uv-step*3.230769))*.070270;
    return float4(parameters.y>2.5 ? membraneRadiance(c) : c.rgb,0);
}
float4 compositePS(ScreenVertex i):SV_Target {
    float2 sampleUV=i.uv;
    float reflection=1;
    if(parameters.y>2.5 && i.uv.y>.78) {
        float depth=(i.uv.y-.78)/.22;
        float bands=sin(depth*85-parameters.x*2.4+.85*sin(i.uv.x*24+depth*8));
        sampleUV.y=.78-depth*.52;
        sampleUV.x+=depth*(.015*bands+.006*sin(depth*147+parameters.x*3));
        reflection=(1-depth)*(.19+.47*pow(.5+.5*bands,2));
    }
    float4 sampleColor=sourceTexture.Sample(sourceTexture_sampler,sampleUV);
    float3 sharp=sampleColor.rgb;
    if(parameters.y>2.5) {
        // The HDR geometry target is single-sampled. Filter moving edge-on
        // membranes at output pixel scale before converting coverage to light.
        float2 offset=.68/viewport.xy;
        float4 neighbors=sourceTexture.Sample(sourceTexture_sampler,sampleUV+offset) +
                         sourceTexture.Sample(sourceTexture_sampler,sampleUV-offset) +
                         sourceTexture.Sample(sourceTexture_sampler,sampleUV+float2(offset.x,-offset.y)) +
                         sourceTexture.Sample(sourceTexture_sampler,sampleUV+float2(-offset.x,offset.y));
        sharp=membraneRadiance(.24*sampleColor+.19*neighbors);
    }
    float3 bloom=bloomTexture.Sample(bloomTexture_sampler,sampleUV).rgb;
    float3 radiance=sharp+bloom*appearance.y*(parameters.y>2.5 ? .68 : 1.8)*lerp(float3(.35,.55,1),1,gradient.w);
    float3 mapped=1-exp(-radiance*optics.y*reflection);
    float alpha=max(mapped.r,max(mapped.g,mapped.b));
    float3 color=mapped;
    if(appearance.w>.5) {
        float3 straight=alpha>.00001 ? mapped/alpha : 0;
        color=lerp(lerp(float3(.05,.09,.2),straight*.25,.45),straight*.43,gradient.w)*alpha;
    }
    // Keep the mandatory outer gutter clean, including the blur footprint.
    float2 edge=min(i.uv,1-i.uv)*viewport.xy;
    float mask=saturate((min(edge.x,edge.y)-1.5)*.5);
    return float4(min(color,alpha)*mask,alpha*mask);
}
)hlsl";
}
}  // namespace cd::scene3d
