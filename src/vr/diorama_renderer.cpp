#include "vr/diorama_renderer.hpp"
#include "grpp/background.hpp"
#include "grpp/phosphor.hpp"
#include "neon_shaders.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <glad/gl.h>
#include <stdexcept>
#include <string>

namespace grpp::vr {
namespace {
constexpr float Pi = 3.14159265358979f;
Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalize(Vec3 a) { return a * (1.f / std::sqrt(dot(a, a))); }

using Matrix = std::array<float, 16>;
Matrix multiply(const float *a, const float *b) {
    Matrix r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row) {
            float s = 0;
            for (int k = 0; k < 4; ++k)
                s += a[k * 4 + row] * b[c * 4 + k];
            r[size_t(c * 4 + row)] = s;
        }
    return r;
}
Matrix invert(const Matrix &m) {
    Matrix inv{};
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] +
             m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] -
             m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] +
             m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] -
              m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] -
             m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] +
             m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] -
             m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] +
              m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] +
             m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] -
             m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] +
              m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] -
              m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
             m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] +
             m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] -
              m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] +
              m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::abs(det) < 1.e-20f)
        throw std::runtime_error("Singular eye matrix");
    for (auto &v : inv)
        v /= det;
    return inv;
}

// Per-vertex style replaces the flat renderer's per-draw uniforms so a whole
// frame batches into a few draws. Logic matches gles_renderer.cpp's sprite shader.
const char *spriteVertexSource = R"(#version 300 es
precision highp float;
layout(location=0) in vec3 position;layout(location=1) in vec2 texcoord;
layout(location=2) in vec4 foregroundIn;layout(location=3) in vec4 backgroundIn;
layout(location=4) in vec4 uvBoundsIn;layout(location=5) in vec4 infoIn;layout(location=6) in vec2 stepIn;
uniform mat4 viewProjection;
out vec2 uv;out vec3 worldPosition;
flat out vec4 foreground;flat out vec4 background;flat out vec4 uvBounds;flat out vec4 info;flat out vec2 sampleStep;
void main(){uv=texcoord;worldPosition=position;foreground=foregroundIn;background=backgroundIn;uvBounds=uvBoundsIn;info=infoIn;sampleStep=stepIn;gl_Position=viewProjection*vec4(position,1.0);}
)";
const char *spriteFragmentSource = R"(#version 300 es
precision highp float;
uniform sampler2D image;uniform float radianceScale;uniform vec4 clipPlanes[4];
HUD_HOLD_OUT
in vec2 uv;in vec3 worldPosition;
flat in vec4 foreground;flat in vec4 background;flat in vec4 uvBounds;flat in vec4 info;flat in vec2 sampleStep;
layout(location=0) out vec4 outputColor;layout(location=1) out vec4 beamCoverage;
float maskAt(vec2 p){if(any(lessThan(p,uvBounds.xy))||any(greaterThan(p,uvBounds.zw)))return 0.0;return texture(image,p).a;}
vec3 encodeLight(vec3 rgb){
#ifdef PHOSPHOR_COLOR
 return vec3(1)-exp(-max(rgb,vec3(0))*radianceScale);
#else
 return rgb;
#endif
}
vec3 encodePremultiplied(vec3 rgb,float a){return a>0.0?encodeLight(rgb/a)*a:encodeLight(rgb);}
void main(){
 if(info.z>0.5&&info.z<1.5)for(int i=0;i<4;++i)if(dot(clipPlanes[i].xyz,worldPosition)+clipPlanes[i].w<0.0)discard;
 if(info.z>1.5&&heldOut(worldPosition,true))discard;
 int mode=int(info.x+0.5);float opacity=info.y;
 beamCoverage=vec4(0);
 if(mode==4){float b=clamp((127.0-203.0/256.0*(159.5-abs(uv.y-159.5)))/255.0,0.0,1.0);outputColor=vec4(encodeLight(vec3(0,0,b)),1);beamCoverage.a=1.0;return;}
 if(mode==3){float a=0.0;for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)a+=maskAt(uv+vec2(float(x),float(y))*sampleStep);outputColor=vec4(encodeLight(foreground.rgb*a*(0.30/9.0)),0.0);return;}
 // The craft's glow on the deck: a round pool of its colour, uv -1..1 across
 // the quad, (1-r^2)^2 from opacity at the middle to nothing at the edge.
 // It's light added like the beams' (screen blend), in the same units at
 // either encoding, before the playfield's own sprites and beams.
 if(mode==5){float r2=dot(uv,uv);float a=opacity*(1.0-r2)*(1.0-r2);if(r2>=1.0||a<0.002)discard;outputColor=vec4(encodeLight(foreground.rgb*a/radianceScale),0.0);return;}
 if(mode==2){if(info.w>0.5&&foreground.a<0.02)discard;outputColor=vec4(encodePremultiplied(foreground.rgb,foreground.a),foreground.a);beamCoverage.a=foreground.a;return;}
 vec4 c=texture(image,clamp(uv,uvBounds.xy,uvBounds.zw));
 if(mode==0){outputColor=vec4(encodeLight(c.rgb),1.0);beamCoverage.a=1.0;return;}
 vec3 rgb=foreground.a>0.5?foreground.rgb*c.a:c.rgb;
 float a=c.a;
 if(background.a>0.5){rgb+=background.rgb*(1.0-c.a);a=1.0;}
 // Lifted sprites write the eye's depth for the pointer; their empty texels don't.
 if(info.w>0.5&&a*opacity<0.02)discard;
 outputColor=vec4(encodePremultiplied(rgb,a)*opacity,a*opacity);
 beamCoverage.a=a*opacity;
})";
// One quad per beam: both endpoints in stage space, projected per eye and
// expanded into the same screen-space capsule the flat BeamMesh builds. Width is
// constant in angle (a vector monitor draws every line alike), set from the
// playfield's angular size so the playfield reads like the flat game.
// The beams are pulled from a float texture (five texels each) by vertex index,
// four vertices a quad, rather than drawn as six-vertex instances (fewer vertex
// invocations, and the Adreno packs them better: 17% less GPU time at 1080 per eye).
const char *beamVertexSource3d = R"(#version 300 es
precision highp float;
uniform highp sampler2D beamData;
vec3 endA,endB;vec4 tint,ramp,style;
uniform mat4 viewProjection;uniform mat4 inverseViewProjection;uniform vec2 viewportSize;
uniform float beamScale;uniform float intensity;uniform vec3 deckNormal;uniform vec4 tightLimits;
out vec2 strokeLocal;out vec2 strokeBeam;out vec4 strokeTint;out vec4 worldH;
flat out vec4 strokeRamp;flat out vec4 beamStyle;flat out float clipEnabled;
void main(){
 int beam=gl_VertexID>>2,corner=gl_VertexID&3;
 ivec2 at=ivec2((beam%BEAMS_PER_ROW)*5,beam/BEAMS_PER_ROW);
 endA=texelFetch(beamData,at,0).xyz;endB=texelFetch(beamData,at+ivec2(1,0),0).xyz;
 tint=texelFetch(beamData,at+ivec2(2,0),0);ramp=texelFetch(beamData,at+ivec2(3,0),0);
 style=texelFetch(beamData,at+ivec2(4,0),0);
 vec4 ca=viewProjection*vec4(endA,1.0),cb=viewProjection*vec4(endB,1.0);
 if(ca.w<0.05||cb.w<0.05){gl_Position=vec4(2,2,2,1);return;}
 vec2 pa=(ca.xy/ca.w*0.5+0.5)*viewportSize,pb=(cb.xy/cb.w*0.5+0.5)*viewportSize;
 float w=clamp(style.x*beamScale,0.35,16.0),radius=min(64.0,max(2.0,w*style.z*2.0));
 // Tight footprint: past the radius where every term of the beam's light and
 // its core exposure is under half a step of the RGB10/R8 targets, a fragment
 // rounds away when blended, so the quad stops there instead of at the halo's
 // full reach. Most grid beams are faint, so most of their reach adds nothing.
 // tightLimits: light limit, exposure limit, point boost, enabled. Stepped
 // ramps (positive count) keep the full reach.
 if(tightLimits.w>0.5&&ramp.w<=0.0){
  float peak,gain=1.0;
  if(ramp.w<0.0){float n=-ramp.w;if(n>32.0){n-=32.0;gain=n;}
   peak=min(1.0,max(ramp.r,max(ramp.g,ramp.b))*n/16711680.0);}
  else peak=max(tint.r,max(tint.g,tint.b))*tightLimits.z;
  // Three light terms, each held under a third of the limit.
  float k=tint.a*intensity*peak*gain*3.0/tightLimits.x;
  float aa2=w*w+0.46209812,h2=w*w*style.z*style.z;
  float r2=aa2*log2(max(.5*gain/tightLimits.y,1.0));
  r2=max(r2,aa2*log2(max(k*w*inversesqrt(aa2),1.0)));
  r2=max(r2,h2*log2(max(k*.22*style.y,1.0)));
  r2=max(r2,h2*5.29*log2(max(k*.018*style.y,1.0)));
  radius=min(radius,sqrt(r2*.25));
 }
 vec2 d=pb-pa;float len=length(d);vec2 u=len>1.e-6?d/len:vec2(1,0),n=vec2(-u.y,u.x);
 float lu=(corner==1||corner==2)?len+radius:-radius,lv=corner>=2?radius:-radius;
 vec2 ndc=(pa+u*lu+n*lv)/viewportSize*2.0-1.0;
 // Each end at its own depth, for effect beams tested against effect sprites.
 gl_Position=vec4(ndc,clamp(lu>len*0.5?cb.z/cb.w:ca.z/ca.w,-1.0,1.0),1);
 strokeLocal=vec2(lu,lv);strokeBeam=vec2(len,w);strokeTint=tint;strokeRamp=ramp;
 beamStyle=vec4(intensity,style.y,style.z,0);clipEnabled=style.w;
 // The stage point under this corner on the beam's own layer plane, carried
 // homogeneously so the screen-linear interpolation stays perspective correct.
 vec4 nearP=inverseViewProjection*vec4(ndc,-1,1),farP=inverseViewProjection*vec4(ndc,1,1);
 vec3 o=nearP.xyz/nearP.w,dir=farP.xyz/farP.w-o;float denom=dot(deckNormal,dir);
 float t=abs(denom)>1.e-9?dot(deckNormal,endA-o)/denom:0.0;vec3 p=o+dir*t;
 float pw=max((viewProjection*vec4(p,1.0)).w,1.e-4);worldH=vec4(p/pw,1.0/pw);
}
)";
// The menu pointer: a thin beam expanded in screen space per eye, and a dot laid
// flat on the deck. Drawn last into the eye picture, depth-tested against the
// lifted sprites there: covered parts show faintly (beam 1/4, dot 1/2).
const char *pointerVertexSource = R"(#version 300 es
precision highp float;
layout(location=0) in vec3 position;layout(location=1) in vec3 other;layout(location=2) in vec4 info;
uniform mat4 viewProjection;uniform vec2 viewportSize;
out vec2 local;flat out float kind;
void main(){
 kind=info.x;local=info.zw;
 vec4 c=viewProjection*vec4(position,1.0);
 if(info.x<0.5){
  vec4 o=viewProjection*vec4(other,1.0);
  vec2 a=c.xy/c.w*viewportSize,b=o.xy/o.w*viewportSize,d=normalize(b-a+vec2(1.e-6,0.0));
  c.xy+=vec2(-d.y,d.x)*info.y*(info.w<0.5?1.0:-1.0)*2.0/viewportSize*c.w;
 }
 gl_Position=c;
}
)";
const char *pointerFragmentSource = R"(#version 300 es
precision highp float;
uniform highp sampler2D sceneDepth;uniform float useDepth;
// tint: colour and light. craftFade: where along the beam its fade toward the
// craft starts (0..1), and 1 for the play pointer (no taper, fades to nothing).
uniform vec4 tint;uniform vec2 craftFade;
in vec2 local;flat in float kind;out vec4 outputColor;
void main(){
 float a;
 if(kind>0.5){float r=length(local);if(r>1.0)discard;a=1.0-smoothstep(0.7,1.0,r);}
 else if(craftFade.y>0.5)a=(1.0-smoothstep(0.4,1.0,abs(local.x)))*0.85*
  (1.0-smoothstep(craftFade.x,1.0,local.y))*smoothstep(0.0,0.08,local.y);
 else a=(1.0-smoothstep(0.4,1.0,abs(local.x)))*mix(0.35,0.9,local.y);
 float stored=useDepth>0.5?texelFetch(sceneDepth,ivec2(gl_FragCoord.xy),0).r:1.0;
 if(gl_FragCoord.z>stored+1.e-6)a*=kind>0.5?0.5:0.25;
 a*=tint.a;
 outputColor=vec4(tint.rgb*a,a);
}
)";
unsigned compile(unsigned kind, const char *source) {
    unsigned shader = glCreateShader(kind);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char text[2048]{};
        glGetShaderInfoLog(shader, sizeof text, nullptr, text);
        glDeleteShader(shader);
        throw std::runtime_error(std::string("Diorama shader: ") + text);
    }
    return shader;
}
unsigned link(const char *vertex, const char *fragment) {
    const unsigned v = compile(GL_VERTEX_SHADER, vertex), f = compile(GL_FRAGMENT_SHADER, fragment);
    const unsigned p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    int ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok)
        throw std::runtime_error("Diorama program link failed");
    return p;
}
// Forward content kept out of the HUD's rectangles as this eye sees them (from
// the real eye position onto the HUD plane). frontOnly: only where it's nearer
// than the HUD plane.
const char *hudHoldOut =
    "uniform vec3 eyePosition,hudCentre,hudNormal,hudRight,hudUp;uniform vec4 hudSize;uniform "
    "vec4 hudRects[6];uniform int hudCount;\n"
    "bool heldOut(vec3 wp,bool frontOnly){if(frontOnly&&dot(wp-hudCentre,hudNormal)<=0.0)return "
    "false;vec3 r=wp-eyePosition;float den=dot(r,hudNormal);if(abs(den)<=1.e-6)return false;vec3 "
    "q=eyePosition+r*(dot(hudCentre-eyePosition,hudNormal)/den)-hudCentre;vec2 g=vec2((dot(q,"
    "hudRight)/hudSize.x+0.5)*hudSize.z,(0.5-dot(q,hudUp)/hudSize.y)*hudSize.w);for(int i=0;i<6;"
    "++i)if(i<hudCount&&all(greaterThan(g,hudRects[i].xy))&&all(lessThan(g,hudRects[i].zw)))"
    "return true;return false;}\n";
std::string spriteFragment(bool phosphor) {
    std::string s = spriteFragmentSource;
    s.replace(s.find("HUD_HOLD_OUT"), 12, hudHoldOut);
    if (phosphor)
        s.insert(s.find('\n') + 1, "#define PHOSPHOR_COLOR\n");
    return s;
}
std::string beamFragment3d() {
    std::string s = beamFragmentSource;
    auto replace = [&](const std::string &from, const std::string &to) {
        const auto pos = s.find(from);
        if (pos == std::string::npos)
            throw std::logic_error("Beam fragment layout changed");
        s.replace(pos, from.size(), to);
    };
    replace("uniform vec4 beamStyle;", std::string("flat in vec4 beamStyle;in vec4 worldH;flat in "
                                                   "float clipEnabled;uniform vec4 clipPlanes[4];") +
                                           hudHoldOut);
    // clipEnabled 1: clipped to the playfield box. 2: in front of the playfield,
    // held out of the HUD's rectangles as this eye sees them, so the HUD is never
    // behind a line that crosses it. 3: an effect, held out where it's nearer
    // than the HUD (it's drawn before the HUD, which covers it where it's behind).
    replace("void main(){",
            "void main(){\n vec3 wp=worldH.xyz/worldH.w;\n if(clipEnabled>0.5&&clipEnabled<1.5){"
            "for(int i=0;i<4;++i)if(dot(clipPlanes[i].xyz,wp)+clipPlanes[i].w<0.0)discard;}\n"
            " if(clipEnabled>1.5&&heldOut(wp,clipEnabled>2.5))discard;");
    return s;
}
float environment(const char *name, float fallback) {
    const char *value = std::getenv(name);
    if (!value || !*value)
        return fallback;
    char *end = nullptr;
    const float parsed = std::strtof(value, &end);
    return end != value && std::isfinite(parsed) ? parsed : fallback;
}
std::array<float, 4> colour(uint16_t value, bool enabled, float scale = 1) {
    const auto c = expand565(value, false);
    return {c.r / 255.f * scale, c.g / 255.f * scale, c.b / 255.f * scale, enabled ? 1.f : 0.f};
}
} // namespace

void DioramaPlacement::applyEnvironment() {
    deckDistance = environment("GRPP_VR_DECK_DISTANCE", deckDistance);
    deckHeight = environment("GRPP_VR_DECK_HEIGHT", deckHeight);
    deckWidth = environment("GRPP_VR_DECK_WIDTH", deckWidth);
    deckDepthScale = environment("GRPP_VR_DECK_DEPTH_SCALE", deckDepthScale);
    deckPitch = environment("GRPP_VR_DECK_PITCH", deckPitch);
    tunnelForward = environment("GRPP_VR_DECK_TUNNEL_FORWARD", tunnelForward);
    // deck_effect_lift (the old top effect layer, metres) reads as the reach of
    // the largest effects when deck_effect_forward isn't set.
    effectForward = environment("GRPP_VR_DECK_EFFECT_LIFT", effectForward);
    effectForward = environment("GRPP_VR_DECK_EFFECT_FORWARD", effectForward);
    effectMedium = environment("GRPP_VR_DECK_EFFECT_MEDIUM", effectMedium);
    effectSmall = environment("GRPP_VR_DECK_EFFECT_SMALL", effectSmall);
    nearFade = environment("GRPP_VR_DECK_NEAR_FADE", nearFade);
    // deck_trail_forward (the trail rising toward you) reads as the trail's
    // depth when deck_trail_depth isn't set: same amount, now into the tunnel.
    trailDepth = environment("GRPP_VR_DECK_TRAIL_FORWARD", trailDepth);
    trailDepth = environment("GRPP_VR_DECK_TRAIL_DEPTH", trailDepth);
    // deck_craft_hover (the old stage-clear hover, metres) reads as the rise
    // when deck_craft_rise isn't set.
    craftRise = environment("GRPP_VR_DECK_CRAFT_HOVER", craftRise);
    craftRise = environment("GRPP_VR_DECK_CRAFT_RISE", craftRise);
    craftGlow = environment("GRPP_VR_DECK_CRAFT_GLOW", craftGlow);
    pointerInPlay = environment("GRPP_VR_POINTER_IN_PLAY", pointerInPlay);
    pointerPulse = environment("GRPP_VR_POINTER_PULSE", pointerPulse);
    repair();
}
void DioramaPlacement::repair() {
    auto fix = [](float &v, float lo, float hi, float fallback) {
        v = std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    fix(deckDistance, .5f, 5.f, 1.5f);
    fix(deckHeight, .3f, 2.5f, 1.2f);
    fix(deckWidth, .2f, 4.f, 1.2f);
    fix(deckDepthScale, .02f, 2.f, .3f);
    fix(deckPitch, 0.f, 80.f, 0.f);
    fix(tunnelForward, 0.f, 1.f, 1.f);
    fix(effectForward, 0.f, 1.f, .9f);
    fix(effectMedium, 0.f, 1.f, .55f);
    fix(effectSmall, 0.f, 1.f, .3f);
    fix(nearFade, .3f, 1.5f, .4f);
    fix(hudLift, 0.f, .2f, .14f);
    fix(trailDepth, 0.f, 1.f, .25f);
    fix(craftRise, 0.f, 1.f, .9f);
    fix(craftGlow, 0.f, 2.f, 1.f);
    fix(pointerInPlay, 0.f, 1.f, 1.f);
    pointerInPlay = pointerInPlay >= .5f ? 1.f : 0.f;
    fix(pointerPulse, 0.f, 1.f, .6f);
    // Effects stay 10 cm behind the near fade. The trail goes back, so it doesn't need to.
    effectForward = std::min(effectForward, std::max(0.f, deckDistance - nearFade - .1f));
    fix(backgroundGap, 0.f, 1.f, .05f);
}

float DioramaPlacement::effectReach(int effectClass) const {
    switch (effectClass) {
    case 3:
        return effectForward;
    case 2:
        return effectForward * effectMedium;
    case 1:
        return effectForward * effectSmall;
    case 4:
        return trailDepth;
    default:
        return 0;
    }
}

DeckFrame deckFrame(const DioramaPlacement &p, int logicalWidth, int logicalHeight) {
    DeckFrame f;
    const float pitch = p.deckPitch * Pi / 180.f, gaze = pitch * .5f;
    // The deck tilts about a point that slides down the seated gaze: at pitch p
    // the view to its centre drops by p/2, so a 90 degree table is seen at 45.
    const Vec3 eye{0, p.deckHeight, 0};
    f.centre = eye + Vec3{0, -std::sin(gaze), -std::cos(gaze)} * p.deckDistance;
    f.normal = {0, std::sin(pitch), std::cos(pitch)};
    f.up = {0, std::cos(pitch), -std::sin(pitch)};
    f.right = {1, 0, 0};
    f.designEye = f.centre + f.normal * p.deckDistance;
    f.logicalWidth = logicalWidth;
    f.logicalHeight = logicalHeight;
    f.width = p.deckWidth;
    f.height = p.deckWidth * float(logicalHeight) / float(logicalWidth);
    return f;
}
DeckLayout worldLayout(int worldWidth, int worldHeight, int viewHeight) {
    DeckLayout l;
    l.worldWidth = worldWidth;
    l.worldHeight = worldHeight;
    l.referenceHeight = float(viewHeight);
    l.world = true;
    return l;
}
DeckLayout panelLayout(int worldWidth, int worldHeight, int canvasWidth, int canvasHeight,
                       float fill) {
    DeckLayout l;
    l.worldWidth = worldWidth;
    l.worldHeight = worldHeight;
    l.scale = std::min(fill * float(worldHeight) / float(canvasHeight),
                       float(worldWidth) / float(canvasWidth));
    l.originX = (float(worldWidth) - l.scale * float(canvasWidth)) * .5f;
    l.originY = (float(worldHeight) - l.scale * float(canvasHeight)) * .5f;
    l.referenceHeight = l.scale * float(canvasHeight);
    return l;
}
namespace {
float forwardEnd(const DioramaPlacement &p) {
    return p.deckDistance - p.tunnelForward * std::max(0.f, p.deckDistance - p.nearFade);
}
} // namespace
float forwardDistance(const DioramaPlacement &p, float ratio, float crossing) {
    // A layer crosses the deck at `crossing` with the speed it had behind it
    // (deck_distance * deck_depth_scale per unit of ratio), then speeds up along
    // a quadratic to reach the end of the forward run at ForwardEndRatio. So the
    // motion is continuous in position and speed across the playfield.
    const float d = p.deckDistance, span = d - forwardEnd(p);
    if (span <= 1.e-4f)
        return d;
    const float run = std::max(crossing - ForwardEndRatio, 1.e-3f);
    const float u = (crossing - std::clamp(ratio, 0.f, crossing)) / run;
    const float a = std::clamp(d * p.deckDepthScale * run / span, 0.f, 2.f);
    const float h = u <= 1 ? a * u + (1 - a) * u * u : 1 + (2 - a) * (u - 1);
    return std::max(d - span * h, .05f);
}
float forwardFade(const DioramaPlacement &p, float distance) {
    const float start = std::max(p.nearFade, forwardEnd(p));
    const float length = std::min(.3f, p.deckDistance - start);
    if (length < 1.e-3f)
        return distance >= p.deckDistance ? 1.f : 0.f;
    const float t = std::clamp((distance - start) / length, 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
Vec3 deckPoint(const DioramaPlacement &p, const DeckFrame &f, float x, float y, float depth,
               bool background, bool hud, float lift) {
    const Vec3 onDeck = f.centre + f.right * ((x / f.logicalWidth - .5f) * f.width) +
                        f.up * ((.5f - y / f.logicalHeight) * f.height);
    if (hud)
        return onDeck + f.normal * p.hudPlane();
    if (lift != 0) // negative sinks behind the deck (the trail)
        return onDeck + f.normal * lift;
    if (depth <= 0 && !background)
        return onDeck;
    // Each layer keeps its centre-eye picture: points move along the ray from the
    // design eye, to deck_distance * (1 + deck_depth_scale * (ratio - 1)) behind
    // the deck and to forwardDistance in front of it.
    const bool forward = p.tunnelForward > 0;
    // The grid and stars cross the deck further out than glyphs do.
    const float crossing = forward && background ? BackgroundCrossRatio : 1.f;
    float distance;
    if (forward && depth < crossing)
        distance = forwardDistance(p, depth, crossing);
    else {
        const float ratio = std::max(depth, crossing);
        float gap = background ? p.backgroundGap : 0.f;
        if (background && forward) {
            // Planes come through the deck now: the gap closes over the last half
            // plane with zero slope at both ends, so nothing jumps or kinks.
            const float t = std::clamp((ratio - crossing) / .5f, 0.f, 1.f);
            gap *= t * t * (3 - 2 * t);
        }
        distance = p.deckDistance * (1.f + p.deckDepthScale * (ratio - crossing)) + gap;
    }
    return f.designEye + (onDeck - f.designEye) * (distance / p.deckDistance);
}

DioramaRenderer::DioramaRenderer(const Assets &assets, DioramaPlacement placement, Loader loader)
    : assets_(assets), placement_(placement) {
    (void)loader; // nothing past the GLES 3.0 core is needed now beams aren't instanced
    placement_.repair();
    frame_ = deckFrame(placement_, LogicalWidth, LogicalHeight);
    active_.worldWidth = LogicalWidth;
    active_.worldHeight = LogicalHeight;
    active_.referenceHeight = LogicalHeight;
    spritePrograms_[0] = link(spriteVertexSource, spriteFragment(false).c_str());
    spritePrograms_[1] = link(spriteVertexSource, spriteFragment(true).c_str());
    for (auto p : spritePrograms_) {
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "image"), 0);
        glUniform1f(glGetUniformLocation(p, "radianceScale"),
                    p == spritePrograms_[1] ? RadianceEncodingScale : 1.f);
    }
    const auto fragment = beamFragment3d();
    std::string beamVertex = beamVertexSource3d;
    beamVertex.insert(beamVertex.find('\n') + 1,
                      "#define BEAMS_PER_ROW " + std::to_string(BeamsPerRow) + "\n");
    beamProgram_ = link(beamVertex.c_str(), fragment.c_str());
    glUseProgram(beamProgram_);
    glUniform1i(glGetUniformLocation(beamProgram_, "beamData"), 3);
    glUniform4f(glGetUniformLocation(beamProgram_, "phosphorResponse"), PointBoost,
                IntersectionBoost, MaximumWhitening, RadianceEncodingScale);
    glUniform1i(glGetUniformLocation(beamProgram_, "roundCull"), 1);
    glUniform1f(glGetUniformLocation(beamProgram_, "intensity"), BeamIntensity);
    tightBeams_ = environment("GRPP_VR_TIGHT_BEAMS", 1.f) > .5f;
    pointerProgram_ = link(pointerVertexSource, pointerFragmentSource);
    glUseProgram(pointerProgram_);
    glUniform1i(glGetUniformLocation(pointerProgram_, "sceneDepth"), 2);
    resolveProgram_ = link(beamResolveVertexSource, beamResolveFragmentSource);
    glUseProgram(resolveProgram_);
    glUniform1i(glGetUniformLocation(resolveProgram_, "radiance"), 0);
    glUniform1i(glGetUniformLocation(resolveProgram_, "exposure"), 1);
    glUniform1i(glGetUniformLocation(resolveProgram_, "orientation"), 0);
    glUniform4f(glGetUniformLocation(resolveProgram_, "phosphorResponse"), PointBoost,
                IntersectionBoost, MaximumWhitening, RadianceEncodingScale);

    glGenVertexArrays(1, &spriteVao_);
    glGenBuffers(1, &spriteBuffer_);
    glBindVertexArray(spriteVao_);
    glBindBuffer(GL_ARRAY_BUFFER, spriteBuffer_);
    const int sizes[7]{3, 2, 4, 4, 4, 4, 2};
    size_t offset = 0;
    for (unsigned i = 0; i < 7; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(SpriteVertex),
                              reinterpret_cast<void *>(offset));
        offset += size_t(sizes[i]) * sizeof(float);
    }
    // No attributes: the beam shader fetches its beam from beamTexture_ by
    // vertex index, through a fixed quad index list.
    glGenVertexArrays(1, &beamVao_);
    glGenBuffers(1, &beamBuffer_);
    glGenBuffers(1, &beamIndices_);
    glGenTextures(1, &beamTexture_);
    glGenVertexArrays(1, &resolveVao_);
    glGenVertexArrays(1, &pointerVao_);
    glGenBuffers(1, &pointerBuffer_);
    glBindVertexArray(pointerVao_);
    glBindBuffer(GL_ARRAY_BUFFER, pointerBuffer_);
    {
        const int sizes[3]{3, 3, 4};
        size_t at = 0;
        for (unsigned i = 0; i < 3; ++i) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(PointerVertex),
                                  reinterpret_cast<void *>(at));
            at += size_t(sizes[i]) * sizeof(float);
        }
    }
    glBindVertexArray(0);
    glGenTextures(int(pages_.size()), pages_.data());
    glGenTextures(1, &rasterTexture_);
    glGenTextures(1, &radiance_);
    glGenTextures(1, &coverage_);
    glGenTextures(1, &depth_);
    glGenFramebuffers(1, &accumulation_);
    reloadPages(assets);
    // Enhanced artwork, the same files and premultiplied pixels the flat
    // renderer uses. Mipmapped: the deck is seen from a moving head, and the
    // flat renderer's plain linear minification would shimmer as it moves.
    for (size_t i = 0; i < artwork_.size(); ++i) {
        ArtworkImage image;
        if (!loadEnhancedArtwork(assets.root(), EnhancedArtwork(i), image))
            continue;
        glGenTextures(1, &artwork_[i]);
        glBindTexture(GL_TEXTURE_2D, artwork_[i]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, image.pixels.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        // The Got You! artwork has crisp pixel faces; flat draws it nearest.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                        EnhancedArtwork(i) == EnhancedArtwork::GotYou ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        artworkSize_[i] = {image.width, image.height};
    }
}
DioramaRenderer::~DioramaRenderer() {
    for (auto p : spritePrograms_)
        glDeleteProgram(p);
    glDeleteProgram(beamProgram_);
    glDeleteProgram(resolveProgram_);
    glDeleteProgram(pointerProgram_);
    const unsigned buffers[]{spriteBuffer_, beamBuffer_, pointerBuffer_, beamIndices_};
    glDeleteBuffers(4, buffers);
    glDeleteTextures(1, &beamTexture_);
    const unsigned arrays[]{spriteVao_, beamVao_, resolveVao_, pointerVao_};
    glDeleteVertexArrays(4, arrays);
    glDeleteTextures(int(pages_.size()), pages_.data());
    glDeleteTextures(int(artwork_.size()), artwork_.data());
    const unsigned textures[]{rasterTexture_, radiance_, coverage_, depth_};
    glDeleteTextures(4, textures);
    glDeleteFramebuffers(1, &accumulation_);
}
void DioramaRenderer::placement(const DioramaPlacement &placement) {
    placement_ = placement;
    placement_.repair();
}
void DioramaRenderer::source(const Canvas &canvas, bool original, double decorativeFrameOffset,
                             const DeckLayout &layout) {
    source_ = &canvas;
    layout_ = layout;
    original_ = original;
    offset_ = std::clamp(decorativeFrameOffset, 0., 1.);
}
void DioramaRenderer::reloadPages(const Assets &assets) {
    // Same transport as the flat renderer: keyed RGBA, prescaled 3x by nearest.
    std::vector<Rgba> pixels;
    for (size_t i = 0; i < pages_.size(); ++i) {
        const auto &image = assets.page(i);
        const int w = image.width * 3, h = image.height * 3;
        pixels.resize(size_t(w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                pixels[size_t(y) * w + x] = expand565(image.at(x / 3, y / 3), true);
        glBindTexture(GL_TEXTURE_2D, pages_[i]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     pixels.empty() ? nullptr : pixels.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}

void DioramaRenderer::prepareFrame(double predictedDisplaySeconds) {
    beams_.clear();
    sprites_.clear();
    commands_.clear();
    stats_ = {};
    if (!source_)
        return;
    const auto buildStart = std::chrono::steady_clock::now();
    frameStep_ = lastSeconds_ < 0 ? -1 : predictedDisplaySeconds - lastSeconds_;
    build(*source_);
    source_ = nullptr;
    // The play pointer's look for this frame: a hue that goes once round the
    // colour wheel every 6 s (a slow sweep, never a flash), lifted a quarter of
    // the way to white like a phosphor line's core, and its light from the
    // sound pulse. Its target fades in and out over 0.2 s as the craft appears
    // and goes (warp-in, death), held where it was last seen.
    {
        const double dt = lastSeconds_ < 0 ? -1 : predictedDisplaySeconds - lastSeconds_;
        lastSeconds_ = predictedDisplaySeconds;
        const float want = craftSeen_ ? 1.f : 0.f;
        if (dt <= 0 || dt > .25)
            craftPresence_ = want;
        else
            craftPresence_ += std::clamp(want - craftPresence_, -float(dt) * 5.f, float(dt) * 5.f);
        const double hue = predictedDisplaySeconds / 6.0;
        for (int i = 0; i < 3; ++i) {
            const float c = .5f + .5f * float(std::cos(2 * 3.14159265358979 * (hue + i / 3.0)));
            pointerColour_[size_t(i)] = .75f * c + .25f;
        }
        pointerLight_ = .55f + .45f * placement_.pointerPulse * std::clamp(pointer_.pulse, 0.f, 1.f);
    }
    const auto uploadStart = std::chrono::steady_clock::now();
    // One upload per frame for everything both eyes draw.
    glBindBuffer(GL_ARRAY_BUFFER, spriteBuffer_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sprites_.size() * sizeof(SpriteVertex)),
                 sprites_.empty() ? nullptr : sprites_.data(), GL_STREAM_DRAW);
    uploadBeams();
    buildPointer();
    glBindBuffer(GL_ARRAY_BUFFER, pointerBuffer_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(pointerVertices_.size() * sizeof(PointerVertex)),
                 pointerVertices_.empty() ? nullptr : pointerVertices_.data(), GL_STREAM_DRAW);
    stats_.beams = beams_.size();
    stats_.spriteVertices = sprites_.size();
    stats_.commands = commands_.size();
    const auto end = std::chrono::steady_clock::now();
    stats_.buildMs = std::chrono::duration<float, std::milli>(uploadStart - buildStart).count();
    stats_.uploadMs = std::chrono::duration<float, std::milli>(end - uploadStart).count();
}

void DioramaRenderer::uploadBeams() {
    const size_t n = beams_.size();
    if (!n)
        return;
    // Into a stream buffer (orphaned each frame), then copied on the GPU into
    // the beam texture, five RGBA32F texels per beam, BeamsPerRow to a row.
    const int rows = int((n + BeamsPerRow - 1) / BeamsPerRow);
    if (rows > beamRows_) {
        beamRows_ = std::max(rows, beamRows_ * 2);
        glBindTexture(GL_TEXTURE_2D, beamTexture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, BeamsPerRow * 5, beamRows_, 0, GL_RGBA,
                     GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    if (n > beamQuads_) {
        // Two triangles per quad over its four vertices, 4i + {0 1 2 2 3 0}.
        beamQuads_ = std::max(n, beamQuads_ * 2);
        std::vector<uint32_t> indices(beamQuads_ * 6);
        for (size_t i = 0; i < beamQuads_; ++i) {
            const uint32_t v = uint32_t(i * 4), quad[6]{v, v + 1, v + 2, v + 2, v + 3, v};
            std::copy(quad, quad + 6, indices.begin() + ptrdiff_t(i * 6));
        }
        glBindVertexArray(beamVao_);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, beamIndices_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(indices.size() * sizeof(uint32_t)),
                     indices.data(), GL_STATIC_DRAW);
        glBindVertexArray(0);
    }
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, beamBuffer_);
    glBufferData(GL_PIXEL_UNPACK_BUFFER, GLsizeiptr(n * sizeof(BeamInstance)), beams_.data(),
                 GL_STREAM_DRAW);
    glBindTexture(GL_TEXTURE_2D, beamTexture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    const int full = int(n / BeamsPerRow), rest = int(n % BeamsPerRow);
    if (full)
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, BeamsPerRow * 5, full, GL_RGBA, GL_FLOAT, nullptr);
    if (rest)
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, full, rest * 5, 1, GL_RGBA, GL_FLOAT,
                        reinterpret_cast<void *>(size_t(full) * BeamsPerRow *
                                                 sizeof(BeamInstance)));
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
}

void DioramaRenderer::refreshPointer() {
    buildPointer();
    glBindBuffer(GL_ARRAY_BUFFER, pointerBuffer_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(pointerVertices_.size() * sizeof(PointerVertex)),
                 pointerVertices_.empty() ? nullptr : pointerVertices_.data(), GL_STREAM_DRAW);
}

uint64_t DioramaRenderer::contentHash() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void *data, size_t bytes) {
        const auto *p = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < bytes; ++i)
            h = (h ^ p[i]) * 1099511628211ull;
    };
    mix(beams_.data(), beams_.size() * sizeof(BeamInstance));
    mix(sprites_.data(), sprites_.size() * sizeof(SpriteVertex));
    for (const auto &c : commands_) {
        const uint64_t v[5]{uint64_t(c.kind), c.texture, c.first, c.count, uint64_t(c.depth)};
        mix(v, sizeof v);
    }
    mix(clipPlanes_.data(), sizeof clipPlanes_);
    mix(hudRects_.data(), sizeof hudRects_);
    mix(&hudRectCount_, sizeof hudRectCount_);
    return h;
}

void DioramaRenderer::build(const Canvas &src) {
    active_ = layout_;
    if (active_.worldWidth <= 0 || active_.worldHeight <= 0) {
        active_ = {};
        active_.worldWidth = src.width();
        active_.worldHeight = src.height();
        active_.pointerOnHud = layout_.pointerOnHud;
    }
    if (active_.referenceHeight <= 0)
        active_.referenceHeight = active_.scale * float(src.height());
    canvasWidth_ = float(src.width());
    canvasHeight_ = float(src.height());
    frame_ = deckFrame(placement_, active_.worldWidth, active_.worldHeight);
    // Four planes through the design eye and the edges of what the canvas
    // covers (the world, or a panel): the layers behind stay inside that box at
    // any head position, like the flat scissor.
    const auto &f = frame_;
    const float x0 = deckX(0), x1 = deckX(canvasWidth_), y0 = deckY(0), y1 = deckY(canvasHeight_);
    const Vec3 corners[4]{deckPoint(placement_, f, x0, y0, 0, false),
                          deckPoint(placement_, f, x1, y0, 0, false),
                          deckPoint(placement_, f, x1, y1, 0, false),
                          deckPoint(placement_, f, x0, y1, 0, false)};
    for (int i = 0; i < 4; ++i) {
        Vec3 n = normalize(cross(corners[i] - f.designEye, corners[(i + 1) % 4] - f.designEye));
        if (dot(n, f.centre - f.designEye) < 0)
            n = n * -1.f;
        // Half a logical pixel of slack keeps edge beams whole, like the flat scissor.
        const float slack = .5f * active_.scale * f.width / float(f.logicalWidth);
        clipPlanes_[size_t(i * 4)] = n.x;
        clipPlanes_[size_t(i * 4 + 1)] = n.y;
        clipPlanes_[size_t(i * 4 + 2)] = n.z;
        clipPlanes_[size_t(i * 4 + 3)] = -dot(n, f.designEye) + slack;
    }
    hudRectCount_ = 0;
    hudOnRay_ = layout_.worldWidth > 0 && !layout_.world && !layout_.pointerOnHud;
    sourceOriginal_ = original_;
    if (original_) {
        raster_.render(src, assets_);
        const auto &pixels = raster_.pixels();
        rasterPixels_.resize(pixels.size());
        for (size_t i = 0; i < pixels.size(); ++i)
            rasterPixels_[i] = expand565(pixels[i], false);
        glBindTexture(GL_TEXTURE_2D, rasterTexture_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        const int w = src.width(), h = src.height();
        if (w == rasterWidth_ && h == rasterHeight_)
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                            rasterPixels_.data());
        else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                         rasterPixels_.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            rasterWidth_ = w;
            rasterHeight_ = h;
        }
        SpriteVertex style{};
        style.uvBounds[2] = style.uvBounds[3] = 1;
        style.info[1] = 1;
        const float lw = float(w), lh = float(h);
        addQuad({{{0, 0}, {lw, 0}, {lw, lh}, {0, lh}}}, {0, 0, 1, 0, 1, 1, 0, 1}, style,
                Kind::Sprites, rasterTexture_, Bucket::Play);
        return;
    }
    const bool forward = placement_.tunnelForward > 0;
    // Compact 3: CPU ramps that match the GPU grid's look, one plane per depth.
    // With the tunnel on, planes keep coming past the playfield to game depth
    // 128, and stars are kept a canvas beyond each edge. The resampled grid and
    // stars go into kept scratch canvases and are read in place of the source's
    // spans, so the source is never copied (same sequence as replaceDecoration
    // then replaceStars).
    const auto &grid = src.decorativeGrid();
    const auto &stars = src.starField();
    const auto &draws = src.draws();
    if (grid.valid) {
        if (grid.first > grid.last || grid.last > draws.size())
            throw std::logic_error("Invalid decorative span");
        auto resampled = grid;
        if (forward) {
            resampled.nearestDepth = 512. * double(ForwardEndRatio);
            resampled.forwardFrom = 512. * double(BackgroundCrossRatio);
            resampled.forwardMargin = 1;
        }
        gridScratch_.clear();
        drawPreciseBackground(gridScratch_, resampled, offset_, 3);
    }
    if (stars.valid) {
        if (stars.first > stars.last || stars.last > draws.size())
            throw std::logic_error("Invalid star span");
        starScratch_.clear();
        if (forward)
            drawPreciseStars(starScratch_, stars, offset_, -240, -320, 480, 640);
        else
            drawPreciseStars(starScratch_, stars, offset_);
    }
    if (src.clearColor()) {
        SpriteVertex style{};
        const auto ink = colour(src.clearColor(), true);
        std::copy(ink.begin(), ink.end(), style.foreground);
        style.info[0] = 2;
        style.info[1] = 1;
        addQuad({{{0, 0}, {canvasWidth_, 0}, {canvasWidth_, canvasHeight_}, {0, canvasHeight_}}},
                {0, 0, 1, 0, 1, 1, 0, 1}, style, Kind::Sprites, pages_[0], Bucket::Play);
    }
    stats_.nearestBackground = stats_.nearestForward = stats_.nearestEffect = 1.e9f;
    // Draw order is layer order, far to near: there's no depth buffer, sprites
    // cover what came before them and beams add light.
    for (auto &list : lists_)
        list.clear();
    std::array<std::array<float, 4>, 6> rects{};
    std::array<int, 6> rectUsed{};
    bool craftFound = false;
    float glowTarget = 0;
    auto visit = [&](const Draw &d, bool star) {
        if (d.referenceOnly || d.sheet == -4 || d.sheet == -2)
            return;
        // With the Enhanced title artwork, its legacy credit line goes, as flat.
        if (d.legacyTitleCredit && artwork_[size_t(EnhancedArtwork::StandardTitle)])
            return;
        const auto where = bucket(d, star);
        lists_[size_t(where)].push_back({&d, star});
        if (d.vrCraft && d.sheet >= 0 && !craftFound) {
            craftFound = true;
            const float cx = deckX(d.x + d.width * .5f), cy = deckY(d.y + d.height * .5f);
            // The core rises off the deck through a stage clear's exit (to
            // deck_craft_rise, no nearer than the class's reach) and comes down
            // through a warp-in, both while you still steer it. The tether
            // stays on the deck, under the craft where its glow is, so the
            // ship always reads as on the playfield.
            const bool up = lifted(where) && where != Bucket::Trail;
            const float reach =
                d.vrHover ? std::min(placement_.craftRise, reachOf(where)) : reachOf(where);
            const float raw = up ? reach * std::clamp(d.vrLift, 0.f, 1.f) : 0.f;
            // The game moves the exit and the warp-in on in ticks 100 ms apart
            // (every 6 game frames), so the height comes in stairs. Two
            // first-order lags at display time round them off: 40 ms each for
            // the warp-in, 100 ms for the exit, whose stairs are 2 cm tall near
            // the top (with 40 ms its speed would still pulse by a third every
            // tick); a craft that's just shown up starts where the game puts it.
            // The same display time again (a frame built twice) holds it.
            const double dt = frameStep_;
            if (!craftSeen_ || dt < 0 || dt > .25)
                craftHoverA_ = craftHoverB_ = raw;
            else {
                const float k = 1.f - float(std::exp(-dt / (d.vrHover ? .1 : .04)));
                craftHoverA_ += (raw - craftHoverA_) * k;
                craftHoverB_ += (craftHoverA_ - craftHoverB_) * k;
            }
            const float lift = up ? std::max(craftHoverB_, 0.f) : 0.f;
            craftHoverShown_ = lift;
            craftAt_ = deckPoint(placement_, frame_, cx, cy, 0, false);
            stats_.craftLift = lift;
            if (lift > 0 && d.width > 0 && d.height > 0) {
                // The glow under it: brightest just off the deck, spreading
                // and fading as it rises. It comes in over the first
                // centimetre, so it's gone as the craft lands; its size goes
                // from the craft's to twice that (at 20 cm and up), dimming as
                // it spreads, and it fades away further up.
                const float in = std::clamp(lift / .01f, 0.f, 1.f);
                const float spread = std::min(1.f + 5.f * lift, 2.f);
                glowTarget = .45f * placement_.craftGlow * in * in * (3 - 2 * in) *
                             std::exp(-lift / .3f) / spread;
                glowX_ = d.x + d.subpixelX + d.width * .5f;
                glowY_ = d.y + d.subpixelY + d.height * .5f;
                glowSize_ = .5f * std::max(d.width, d.height) * spread;
                // The craft's own hue, as the game paints it, at full
                // brightness: the exit's core darkens as it rises, and the
                // glow's strength already says how bright it is.
                const auto ink = d.paint.foreground ? colour(d.paint.foreground, true)
                                                    : colour(d.color, true);
                const float top = std::max({ink[0], ink[1], ink[2]});
                glowColour_ = top > .05f ? std::array<float, 3>{ink[0] / top, ink[1] / top,
                                                                ink[2] / top}
                                         : std::array<float, 3>{.55f, .95f, 1.f};
            }
            stats_.craftX = cx;
            stats_.craftY = cy;
        }
        if (where != Bucket::Hud)
            return;
        // One rectangle per HUD group (each anchor, screen text, the rest).
        const int group = d.vrLayer == VrLayer::Screen ? 5 : int(d.hudAnchor);
        const float ax = deckX(d.x), ay = deckY(d.y),
                    bx = deckX(d.sheet == -3 ? d.endX : d.x + d.width),
                    by = deckY(d.sheet == -3 ? d.endY : d.y + d.height);
        auto &r = rects[size_t(group)];
        const std::array<float, 4> box{std::min(ax, bx), std::min(ay, by), std::max(ax, bx),
                                       std::max(ay, by)};
        if (!rectUsed[size_t(group)])
            r = box;
        else
            r = {std::min(r[0], box[0]), std::min(r[1], box[1]), std::max(r[2], box[2]),
                 std::max(r[3], box[3])};
        rectUsed[size_t(group)] = 1;
    };
    for (size_t i = 0; i <= draws.size(); ++i) {
        if (grid.valid && i == grid.first) {
            for (const auto &d : gridScratch_.draws())
                visit(d, false);
            if (grid.last > i) {
                i = grid.last - 1;
                continue;
            }
        }
        if (stars.valid && i == stars.first) {
            for (const auto &d : starScratch_.draws())
                visit(d, true);
            if (stars.last > i) {
                i = stars.last - 1;
                continue;
            }
        }
        if (i < draws.size())
            visit(draws[i], false);
    }
    for (size_t g = 0; g < rects.size(); ++g)
        if (rectUsed[g]) {
            const float m = 3 * active_.scale; // a little room around the glyphs
            std::array<float, 4> r{rects[g][0] - m, rects[g][1] - m, rects[g][2] + m,
                                   rects[g][3] + m};
            if (hudOnRay_) {
                // Where the HUD draws are on its plane (see place()).
                const float k = 1 - placement_.hudPlane() / placement_.deckDistance,
                            cx = frame_.logicalWidth * .5f, cy = frame_.logicalHeight * .5f;
                r = {cx + (r[0] - cx) * k, cy + (r[1] - cy) * k, cx + (r[2] - cx) * k,
                     cy + (r[3] - cy) * k};
            }
            std::copy(r.begin(), r.end(), hudRects_.begin() + hudRectCount_ * 4);
            ++hudRectCount_;
        }
    // Far to near. The trail sinks behind the deck, among the layers there, so
    // it goes first and writes its depth; those layers are tested against it,
    // and the playfield covers it.
    // The glow's strength as shown follows its target through two 100 ms lags,
    // so it never pops: when the craft goes, or lands in a frame at the end of
    // a warp-in, it fades out where it was.
    {
        const double dt = frameStep_;
        if (!craftGlow_)
            glowA_ = glowShown_ = 0;
        else if (dt <= 0 || dt > .25)
            glowA_ = glowShown_ = glowTarget;
        else {
            const float k = 1.f - float(std::exp(-dt / .1));
            glowA_ += (glowTarget - glowA_) * k;
            glowShown_ += (glowA_ - glowShown_) * k;
        }
    }
    stats_.glowStrength = stats_.glowRadius = 0;
    for (const Bucket b : {Bucket::Trail, Bucket::Behind, Bucket::Play, Bucket::Effect1,
                           Bucket::Effect2, Bucket::Effect3, Bucket::Hud, Bucket::Forward}) {
        // The craft's glow goes on the deck first, over what's behind it and
        // under everything on the playfield.
        if (b == Bucket::Play)
            addCraftGlow();
        for (const auto &[d, star] : lists_[size_t(b)])
            addDraw(*d, star, b);
    }
    if (stats_.nearestBackground > 1.e8f)
        stats_.nearestBackground = 0;
    if (stats_.nearestForward > 1.e8f)
        stats_.nearestForward = 0;
    if (stats_.nearestEffect > 1.e8f)
        stats_.nearestEffect = 0;
    craftSeen_ = craftFound;
}

DioramaRenderer::Bucket DioramaRenderer::bucket(const Draw &d, bool star) const {
    if (d.hudAnchor != HudAnchor::None || d.vrLayer == VrLayer::Screen)
        return Bucket::Hud;
    if (d.sheet == -3) {
        const bool background = d.decorative || star;
        // In front of the playfield in the game's own perspective: tunnel planes
        // past game depth 512, stars inside period / 12, glyphs under scale 4096.
        if (d.depth > 0 && d.depth < (background ? BackgroundCrossRatio : 1.f) &&
            placement_.tunnelForward > 0)
            return Bucket::Forward;
        if (background || d.depth > 1)
            return Bucket::Behind;
    }
    switch (d.vrLayer) {
    case VrLayer::Trail:
        return placement_.trailDepth > 0 ? Bucket::Trail : Bucket::Play;
    case VrLayer::Effect1:
        return Bucket::Effect1;
    case VrLayer::Effect2:
        return Bucket::Effect2;
    case VrLayer::Effect3:
        return Bucket::Effect3;
    default:
        return Bucket::Play;
    }
}

void DioramaRenderer::addDraw(const Draw &d, bool star, Bucket where) {
    if (lifted(where))
        ++stats_.effectDraws;
    if (d.sheet != -3) {
        addSprite(d, where);
        return;
    }
    Draw beam = d;
    // Far stars fade in over the last quarter of their travel, so the wrap back
    // to the far end never pops. Grid planes already shade their farthest plane
    // darkest.
    if (star && d.depth > 0)
        beam.energy *= std::clamp((12.f - d.depth) / 3.f, 0.f, 1.f);
    addBeam(beam, d.decorative || star, where);
}

float DioramaRenderer::reachOf(Bucket where) const {
    return placement_.effectReach(where == Bucket::Trail ? 4
                                                         : int(where) - int(Bucket::Effect1) + 1);
}
// Effects in depth: each draw at its own share of its class's reach. The trail's
// comes back negative: behind the deck.
float DioramaRenderer::liftOf(const Draw &d, Bucket where, bool end) {
    if (!lifted(where))
        return 0;
    const float lift = d.vrCraft && where != Bucket::Trail
                           ? craftHoverShown_
                           : reachOf(where) * std::clamp(end ? d.vrLiftEnd : d.vrLift, 0.f, 1.f);
    if (where == Bucket::Trail) {
        // The trail sinks back into the tunnel with age.
        stats_.deepestTrail = std::max(stats_.deepestTrail, lift);
        return -lift;
    }
    stats_.nearestEffect = std::min(stats_.nearestEffect, placement_.deckDistance - lift);
    return lift;
}

// On a panel (menus, the frontend), the HUD plane's draws go along the rays
// from the design eye rather than straight off the deck, so from there they
// land where the flat game puts them. The frontend draws some text twice, on
// the panel and again as the game's screen text (the level select's caption
// and actions), and the two copies have to stay on top of each other. The
// world deck's HUD keeps its anchors at the world's edges.
Vec3 DioramaRenderer::place(float x, float y, float depth, bool background, bool hud,
                            float lift) const {
    if (!hud || !hudOnRay_)
        return deckPoint(placement_, frame_, x, y, depth, background, hud, lift);
    const Vec3 onDeck = deckPoint(placement_, frame_, x, y, 0, false);
    const float d = placement_.deckDistance;
    return frame_.designEye + (onDeck - frame_.designEye) * ((d - placement_.hudPlane()) / d);
}

void DioramaRenderer::addBeam(const Draw &d, bool background, Bucket where) {
    const bool point = d.x == d.endX && d.y == d.endY,
               gridDot = d.decorative && d.patternedBeam && point;
    const int profile = gridDot ? 2 : d.patternedBeam ? 1 : 0;
    const auto c = expand565(d.rampSteps ? d.rampEndColor : d.color, false);
    float energy = d.energy * (gridDot ? 2.5f : 1.f);
    if (std::max({c.r, c.g, c.b}) == 0 || energy <= 0)
        return;
    const bool hud = where == Bucket::Hud;
    const bool effect = lifted(where);
    const float liftA = liftOf(d, where, false), liftB = liftOf(d, where, true);
    if (where == Bucket::Forward) {
        // Gone before it reaches the face.
        const float distance =
            forwardDistance(placement_, d.depth, background ? BackgroundCrossRatio : 1.f);
        energy *= forwardFade(placement_, distance);
        if (background) {
            // Behind the deck a plane is clipped to the canvas's edges; in front
            // it's drawn a canvas beyond them. What's past the edge fades in as
            // the plane comes through (none of it at the crossing, where the clip
            // was) and fades out toward the end of the margin, so nothing pops at
            // either boundary as the lattice opens out.
            const float mx = .5f * (d.x + d.endX), my = .5f * (d.y + d.endY);
            const float out = std::max(std::max(-mx, mx - canvasWidth_) / canvasWidth_,
                                       std::max(-my, my - canvasHeight_) / canvasHeight_);
            if (out > 0) {
                const float t = std::clamp((BackgroundCrossRatio - d.depth) / .5f, 0.f, 1.f);
                energy *= std::clamp(1.f - out / std::max(t, 1.e-4f), 0.f, 1.f);
            }
        }
        if (energy <= .002f)
            return;
        stats_.nearestForward = std::min(stats_.nearestForward, distance);
        ++stats_.forwardBeams;
    }
    BeamInstance b{};
    const bool layered = background || d.depth > 0;
    const Vec3 a = place(deckX(d.x), deckY(d.y), d.depth, background, hud,
                             liftA),
               e = place(deckX(d.endX), deckY(d.endY), d.depth, background,
                             hud, liftB);
    b.a[0] = a.x, b.a[1] = a.y, b.a[2] = a.z;
    b.b[0] = e.x, b.b[1] = e.y, b.b[2] = e.z;
    b.tint[0] = c.r / 255.f, b.tint[1] = c.g / 255.f, b.tint[2] = c.b / 255.f;
    b.tint[3] = std::clamp(energy, 0.f, 8.f);
    if (d.rampSteps) {
        const int n = d.rampSteps > 0    ? d.rampSteps
                      : d.rampSteps < -32 ? -d.rampSteps - 32
                                          : -d.rampSteps;
        const uint32_t k = d.rampColor;
        b.ramp[0] = float(((k >> 8) & 0xff0000u) / unsigned(n));
        b.ramp[1] = float((k & 0xff0000u) / unsigned(n));
        b.ramp[2] = float(((k & 0xff00u) << 8) / unsigned(n));
        b.ramp[3] = float(d.rampSteps);
    }
    b.style[0] = (profile ? 1.4f : 2.f) * d.beamWidth * (d.patternedBeam && point ? 2.f / 1.4f : 1.f);
    b.style[1] = gridDot ? .42f : profile == 1 ? .14f : .38f;
    b.style[2] = gridDot ? 3.f : profile == 1 ? 2.f : 4.f;
    // Behind and on the playfield: clipped to its box. The HUD: unclipped. In
    // front: free of the box, held out of the HUD. Effects: free of the box, held
    // out of the HUD where they're nearer than it.
    // The trail is behind the deck, so it's clipped to the box like the layers there.
    b.style[3] = where == Bucket::Forward          ? 2.f
                 : effect && where != Bucket::Trail ? 3.f
                 : hud                              ? 0.f
                                                    : 1.f;
    if (layered && where == Bucket::Behind) {
        const Vec3 v = a - frame_.designEye;
        const float distance = std::sqrt(dot(v, v));
        if (background) {
            stats_.nearestBackground = std::min(stats_.nearestBackground, distance);
            stats_.farthestBackground = std::max(stats_.farthestBackground, distance);
        } else
            ++stats_.depthBeams;
    }
    // Effect beams are depth-tested against the effect sprites, so a fragment
    // nearer than a spark hides it and one behind it doesn't. So are the layers
    // behind the deck while the trail sinks among them: it's drawn first.
    const int depth = effect || (where == Bucket::Behind && !lists_[size_t(Bucket::Trail)].empty())
                          ? 3
                          : 0;
    if (commands_.empty() || commands_.back().kind != Kind::Beams ||
        commands_.back().depth != depth)
        commands_.push_back({Kind::Beams, 0, beams_.size(), 0, depth});
    beams_.push_back(b);
    ++commands_.back().count;
    stats_.gridDots += gridDot;
    stats_.gridRamps += d.decorative && d.rampSteps != 0;
}

void DioramaRenderer::addQuad(const std::array<std::array<float, 2>, 4> &logical,
                              const std::array<float, 8> &uv, const SpriteVertex &style, Kind kind,
                              unsigned texture, Bucket where, float lift) {
    const bool hud = where == Bucket::Hud;
    const bool effect = lifted(where);
    const int depth = kind != Kind::Sprites ? 0 : hud ? 1 : effect ? 2 : 0;
    if (commands_.empty() || commands_.back().kind != kind || commands_.back().texture != texture ||
        commands_.back().depth != depth)
        commands_.push_back({kind, texture, sprites_.size(), 0, depth});
    for (int k : {0, 1, 2, 0, 2, 3}) {
        SpriteVertex v = style;
        const Vec3 p = place(deckX(logical[size_t(k)][0]),
                                 deckY(logical[size_t(k)][1]), 0, false, hud, lift);
        v.position[0] = p.x, v.position[1] = p.y, v.position[2] = p.z;
        v.uv[0] = uv[size_t(k * 2)];
        v.uv[1] = uv[size_t(k * 2 + 1)];
        // 1: clipped to the playfield box (the trail, behind the deck, too).
        // 2: held out of the HUD where nearer.
        v.info[2] = hud ? 0.f : effect && where != Bucket::Trail ? 2.f : 1.f;
        v.info[3] = depth ? 1.f : 0.f;
        sprites_.push_back(v);
    }
    commands_.back().count += 6;
}

void DioramaRenderer::addCraftGlow() {
    if (glowShown_ < .002f || glowSize_ <= 0)
        return;
    SpriteVertex style{};
    style.info[0] = 5;
    style.info[1] = glowShown_;
    std::copy(glowColour_.begin(), glowColour_.end(), style.foreground);
    style.foreground[3] = 1;
    const float x = glowX_, y = glowY_, r = glowSize_;
    addQuad({{{x - r, y - r}, {x + r, y - r}, {x + r, y + r}, {x - r, y + r}}},
            {-1, -1, 1, -1, 1, 1, -1, 1}, style, Kind::Glow, pages_[0], Bucket::Play, 0);
    const Vec3 p0 = place(deckX(x), deckY(y), 0, false, false, 0),
               p1 = place(deckX(x + r), deckY(y), 0, false, false, 0);
    const Vec3 step = p1 - p0;
    stats_.glowStrength = glowShown_;
    stats_.glowRadius = std::sqrt(dot(step, step));
    std::copy(glowColour_.begin(), glowColour_.end(), stats_.glowColour);
}

void DioramaRenderer::addSprite(const Draw &source, Bucket where) {
    Draw d = source;
    const float lw = canvasWidth_, lh = canvasHeight_;
    SpriteVertex style{};
    const float lift = liftOf(d, where, false);
    if (d.sheet == -1 && !d.smoothIntro) {
        const auto ink = colour(d.color, true, d.opacity);
        std::copy(ink.begin(), ink.end(), style.foreground);
        style.foreground[3] = d.opacity;
        style.info[0] = 2;
        style.info[1] = 1;
        addQuad({{{d.x, d.y}, {d.x + d.width, d.y}, {d.x + d.width, d.y + d.height},
                  {d.x, d.y + d.height}}},
                {0, 0, 1, 0, 1, 1, 0, 1}, style, Kind::Sprites, pages_[0], where, lift);
        return;
    }
    if (d.smoothIntro) {
        style.info[0] = 4;
        style.info[1] = 1;
        const float v0 = -d.y / d.height, v1 = (lh - d.y) / d.height;
        addQuad({{{0, 0}, {lw, 0}, {lw, lh}, {0, lh}}}, {0, v0, 1, v0, 1, v1, 0, v1}, style,
                Kind::Sprites, pages_[0], where, lift);
        return;
    }
    if (d.sheet < 0 || size_t(d.sheet) >= pages_.size())
        return;
    // Enhanced artwork replaces the source sprite (Original is the raster and
    // never gets here). Its UVs are the draw's part of the sprite, as flat.
    const auto which = enhancedArtworkFor(d, assets_.arse());
    const unsigned artworkTexture =
        which == EnhancedArtwork::None ? 0u : artwork_[size_t(which)];
    const bool mirrorArrow = artworkTexture && d.levelSelectArrow && d.spriteId == 3;
    const auto &page = assets_.page(size_t(d.sheet));
    const float tw = float(artworkTexture ? artworkSize_[size_t(which)][0] : page.width),
                th = float(artworkTexture ? artworkSize_[size_t(which)][1] : page.height);
    if (tw <= 0 || th <= 0)
        return;
    float u0 = d.source.x / tw, v0 = d.source.y / th, u1 = (d.source.x + d.source.width) / tw,
          v1 = (d.source.y + d.source.height) / th;
    const float texels = artworkTexture ? 1.f : 3.f; // the pages are prescaled 3x
    if (artworkTexture) {
        const auto &s = assets_.sprite(size_t(d.spriteId));
        u0 = float(d.source.x - s.x) / float(s.width);
        v0 = float(d.source.y - s.y) / float(s.height);
        u1 = float(d.source.x + d.source.width - s.x) / float(s.width);
        v1 = float(d.source.y + d.source.height - s.y) / float(s.height);
        if (mirrorArrow) {
            const float left = 1.f - u1;
            u1 = 1.f - u0;
            u0 = left;
        }
        if (d.titleLogo)
            d.height = d.width * th / tw;
    }
    style.uvBounds[0] = u0 + .5f / (tw * texels);
    style.uvBounds[1] = v0 + .5f / (th * texels);
    style.uvBounds[2] = u1 - .5f / (tw * texels);
    style.uvBounds[3] = v1 - .5f / (th * texels);
    const unsigned texture = artworkTexture ? artworkTexture : pages_[size_t(d.sheet)];
    const auto fg = colour(d.paint.foreground, d.paint.foreground != 0),
               bg = colour(d.paint.background, d.paint.background != 0);
    std::copy(fg.begin(), fg.end(), style.foreground);
    std::copy(bg.begin(), bg.end(), style.background);
    const float cx = d.x + d.subpixelX + d.width * .5f, cy = d.y + d.subpixelY + d.height * .5f;
    const float cs = std::cos(d.angle), sn = std::sin(d.angle);
    auto corners = [&](float grow) {
        std::array<std::array<float, 2>, 4> q{};
        constexpr int unit[4][2]{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (int i = 0; i < 4; ++i) {
            const float sx = unit[i][0] ? 1.f : -1.f, sy = unit[i][1] ? 1.f : -1.f;
            const float dx = (unit[i][0] - .5f) * d.width, dy = (unit[i][1] - .5f) * d.height;
            q[size_t(i)] = {cx + cs * dx - sn * dy + sx * grow, cy + sn * dx + cs * dy + sy * grow};
        }
        return q;
    };
    if (d.silhouette && !artworkTexture) {
        SpriteVertex glow = style;
        glow.info[0] = 3;
        glow.info[1] = 1;
        glow.step[0] = 1.5f / tw;
        glow.step[1] = 1.5f / th;
        const float gu = 2 / tw, gv = 2 / th;
        addQuad(corners(2), {u0 - gu, v0 - gv, u1 + gu, v0 - gv, u1 + gu, v1 + gv, u0 - gu, v1 + gv},
                glow, Kind::Glow, pages_[size_t(d.sheet)], where, lift);
    }
    style.info[0] = d.paint.keyed ? 1.f : 0.f;
    style.info[1] = d.opacity * (d.silhouette ? .55f : 1.f);
    if (mirrorArrow) // the quad's corners swap ends, as flat
        addQuad(corners(0), {u1, v0, u0, v0, u0, v1, u1, v1}, style, Kind::Sprites, texture, where,
                lift);
    else
        addQuad(corners(0), {u0, v0, u1, v0, u1, v1, u0, v1}, style, Kind::Sprites, texture, where,
                lift);
    // The craft's core (sprite 111) flies off the playfield whole as the craft
    // leaves: it isn't cut out of the HUD's rectangles, so a centred
    // announcement can't punch a hole in it. It's one small sprite; the text is
    // drawn after it and stays readable.
    if (where == Bucket::Effect3 && d.spriteId == 111)
        for (size_t i = sprites_.size() - 6; i < sprites_.size(); ++i)
            sprites_[i].info[2] = 0;
}

void DioramaRenderer::ensureTargets(int width, int height) {
    if (width == targetWidth_ && height == targetHeight_)
        return;
    glBindTexture(GL_TEXTURE_2D, radiance_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB10_A2, width, height, 0, GL_RGBA,
                 GL_UNSIGNED_INT_2_10_10_10_REV, nullptr);
    for (unsigned t : {radiance_, coverage_}) {
        glBindTexture(GL_TEXTURE_2D, t);
        if (t == coverage_)
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE,
                         nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, depth_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT,
                 GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, accumulation_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, radiance_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, coverage_, 0);
    const GLenum attachments[]{GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, attachments);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("Diorama accumulation framebuffer incomplete");
    targetWidth_ = width;
    targetHeight_ = height;
}

void DioramaRenderer::renderEye(int, const EyeView &view) {
    if (view.width <= 0 || view.height <= 0)
        return;
    const auto viewProjection = multiply(view.projection, view.view);
    const auto inverse = invert(viewProjection);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    const bool phosphor = !sourceOriginal_;
    if (phosphor) {
        ensureTargets(view.width, view.height);
        glBindFramebuffer(GL_FRAMEBUFFER, accumulation_);
        const GLfloat zero[]{0, 0, 0, 0};
        glViewport(0, 0, view.width, view.height);
        glClearBufferfv(GL_COLOR, 0, zero);
        glClearBufferfv(GL_COLOR, 1, zero);
        const GLfloat far = 1;
        glDepthMask(GL_TRUE);
        glClearBufferfv(GL_DEPTH, 0, &far);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, view.framebuffer);
        glViewport(0, 0, view.width, view.height);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    // Lines keep the angular width they'd have on a flat screen the size of the
    // playfield: 2 px per 720 px of playfield height.
    const float focal = view.projection[5] * view.height * .5f;
    // On the world deck that's the flat game's screen height, not the world's.
    const float beamScale = focal * frame_.height * (active_.referenceHeight / frame_.logicalHeight) /
                            placement_.deckDistance / 720.f;
    const unsigned sprite = spritePrograms_[phosphor ? 1 : 0];
    glUseProgram(sprite);
    glUniformMatrix4fv(glGetUniformLocation(sprite, "viewProjection"), 1, GL_FALSE,
                       viewProjection.data());
    glUniform4fv(glGetUniformLocation(sprite, "clipPlanes"), 4, clipPlanes_.data());
    glUseProgram(beamProgram_);
    glUniformMatrix4fv(glGetUniformLocation(beamProgram_, "viewProjection"), 1, GL_FALSE,
                       viewProjection.data());
    glUniformMatrix4fv(glGetUniformLocation(beamProgram_, "inverseViewProjection"), 1, GL_FALSE,
                       inverse.data());
    glUniform2f(glGetUniformLocation(beamProgram_, "viewportSize"), float(view.width),
                float(view.height));
    glUniform1f(glGetUniformLocation(beamProgram_, "beamScale"), beamScale);
    // Under 0.45 of a step: light is encoded as 1 - exp(-light * scale) <= light * scale.
    glUniform4f(glGetUniformLocation(beamProgram_, "tightLimits"),
                .45f / 1023.f / RadianceEncodingScale, .45f / 255.f, PointBoost,
                tightBeams_ ? 1.f : 0.f);
    glUniform3f(glGetUniformLocation(beamProgram_, "deckNormal"), frame_.normal.x,
                frame_.normal.y, frame_.normal.z);
    glUniform4fv(glGetUniformLocation(beamProgram_, "clipPlanes"), 4, clipPlanes_.data());
    // The HUD hold-out, for forward lines and for effects (sprites and beams).
    for (const unsigned program : {beamProgram_, sprite}) {
        const auto &f = frame_;
        const Vec3 hud = f.centre + f.normal * placement_.hudPlane();
        glUseProgram(program);
        glUniform3f(glGetUniformLocation(program, "eyePosition"), view.eyePosition[0],
                    view.eyePosition[1], view.eyePosition[2]);
        glUniform3f(glGetUniformLocation(program, "hudCentre"), hud.x, hud.y, hud.z);
        glUniform3f(glGetUniformLocation(program, "hudNormal"), f.normal.x, f.normal.y,
                    f.normal.z);
        glUniform3f(glGetUniformLocation(program, "hudRight"), f.right.x, f.right.y, f.right.z);
        glUniform3f(glGetUniformLocation(program, "hudUp"), f.up.x, f.up.y, f.up.z);
        glUniform4f(glGetUniformLocation(program, "hudSize"), f.width, f.height,
                    float(f.logicalWidth), float(f.logicalHeight));
        glUniform4fv(glGetUniformLocation(program, "hudRects"), 6, hudRects_.data());
        glUniform1i(glGetUniformLocation(program, "hudCount"), hudRectCount_);
    }
    glActiveTexture(GL_TEXTURE0);
    unsigned program = 0;
    for (const auto &command : commands_) {
        if (command.kind == Kind::Beams) {
            if (program != beamProgram_)
                glUseProgram(program = beamProgram_);
            glBindVertexArray(beamVao_);
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D, beamTexture_);
            glActiveTexture(GL_TEXTURE0);
            glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE);
            // Effect beams: hidden where an effect sprite is nearer, never
            // writing depth (they're light, not surfaces).
            if (command.depth == 3 && phosphor) {
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                glDepthMask(GL_FALSE);
            } else
                glDisable(GL_DEPTH_TEST);
            glDrawElements(GL_TRIANGLES, GLsizei(command.count * 6), GL_UNSIGNED_INT,
                           reinterpret_cast<void *>(command.first * 6 * sizeof(uint32_t)));
            continue;
        }
        // Lifted sprites leave their depth for the pointer. Effect sprites,
        // each at its own depth, are depth-tested among themselves, so the
        // nearest fragment wins whatever order they came in. The HUD is drawn
        // after them, in front, and always writes.
        if (command.depth && phosphor) {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(command.depth == 2 ? GL_LESS : GL_ALWAYS);
            glDepthMask(GL_TRUE);
        } else
            glDisable(GL_DEPTH_TEST);
        if (program != sprite)
            glUseProgram(program = sprite);
        glBindVertexArray(spriteVao_);
        glBindTexture(GL_TEXTURE_2D, command.texture);
        if (command.kind == Kind::Glow)
            glBlendFuncSeparate(GL_ONE, phosphor ? GL_ONE_MINUS_SRC_COLOR : GL_ONE, GL_ZERO,
                                GL_ONE);
        else if (phosphor)
            glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
        else
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDrawArrays(GL_TRIANGLES, GLint(command.first), GLsizei(command.count));
    }
    if (phosphor) {
        glBindFramebuffer(GL_FRAMEBUFFER, view.framebuffer);
        glViewport(0, 0, view.width, view.height);
        glDisable(GL_BLEND);
        glUseProgram(resolveProgram_);
        glBindVertexArray(resolveVao_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, coverage_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, radiance_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_BLEND);
    }
    glDisable(GL_DEPTH_TEST);
    drawPointer(viewProjection.data(), view.width, view.height, phosphor);
    glBindVertexArray(0);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

void DioramaRenderer::buildPointer() {
    pointerVertices_.clear();
    stats_.pointerShown = stats_.pointerOnDeck = false;
    if (!pointer_.visible)
        return;
    const auto &r = pointer_.aim;
    const Vec3 o{r.origin[0], r.origin[1], r.origin[2]}, d{r.direction[0], r.direction[1],
                                                          r.direction[2]};
    const auto &f = frame_;
    // Where the aim meets the deck (or the HUD plane under a pause menu), or
    // 1.5 m out when it misses.
    const float lift = layout_.pointerOnHud ? placement_.hudPlane() : 0.f;
    const Vec3 centre = f.centre + f.normal * lift;
    float length = 1.5f;
    const float denom = dot(d, f.normal);
    bool onDeck = false;
    Vec3 hit{};
    if (denom < -1.e-6f) {
        const float t = dot(centre - o, f.normal) / denom;
        const Vec3 local = o + d * t - centre;
        const float u = dot(local, f.right) / f.width, v = dot(local, f.up) / f.height;
        if (t > 0 && std::abs(u) <= .5f && std::abs(v) <= .5f) {
            onDeck = true;
            hit = o + d * t;
            length = t;
        }
    }
    auto beam = [&](const Vec3 &p, const Vec3 &q, float side, float along) {
        PointerVertex v{};
        v.position[0] = p.x, v.position[1] = p.y, v.position[2] = p.z;
        v.other[0] = q.x, v.other[1] = q.y, v.other[2] = q.z;
        v.info[0] = 0;
        v.info[1] = side * 1.5f;
        v.info[2] = side;
        v.info[3] = along;
        pointerVertices_.push_back(v);
    };
    // Dot: flat on the surface, 1 cm toward the viewer, 7 mm across at full size.
    auto dot7 = [&](float size) {
        const Vec3 c = hit + f.normal * .01f;
        const float radius = .0035f * size;
        const float corner[6][2]{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
        for (const auto &k : corner) {
            PointerVertex v{};
            const Vec3 p = c + f.right * (k[0] * radius) + f.up * (k[1] * radius);
            v.position[0] = p.x, v.position[1] = p.y, v.position[2] = p.z;
            v.info[0] = 1;
            v.info[2] = k[0];
            v.info[3] = k[1];
            pointerVertices_.push_back(v);
        }
    };
    if (pointer_.toCraft) {
        // In play: from the hand to the craft, fading out over its last 35 cm so
        // the craft itself is never covered, ending 3 cm short. No dot: the craft
        // is where the beam lands. It ends on the deck under the craft, also
        // while the core hovers through a stage clear or comes down through a
        // warp-in, where the craft's glow is. With no craft (after the exit, a death, before a
        // warp-in) it doesn't go: over the same 0.2 s its end slides to where
        // the aim meets the deck and the dot grows there, as in menus.
        if (placement_.pointerInPlay < .5f)
            return;
        const float p = std::clamp(craftPresence_, 0.f, 1.f);
        const Vec3 aimEnd = o + d * length;
        const Vec3 end = craftAt_ * p + aimEnd * (1 - p);
        const Vec3 to = end - o;
        const float span = std::sqrt(dot(to, to));
        if (span < .1f)
            return;
        const Vec3 dir = to * (1.f / span);
        const float shortBy = .03f * p + .02f * (1 - p);
        const Vec3 a = o + dir * .03f, b = o + dir * (span - shortBy);
        // Toward the craft: the last 35 cm. Toward the deck: the last 4 cm, into the dot.
        const float run = std::max(span - .06f, .1f);
        craftFadeStart_ = std::clamp(p * (1.f - .35f / run) + (1 - p) * (1.f - .04f / run), 0.f,
                                     .99f);
        stats_.pointerShown = stats_.pointerToCraft = true;
        stats_.pointerOnDeck = onDeck && p < 1;
        stats_.craftPresence = craftPresence_;
        stats_.pointerLight = pointerLight_;
        stats_.pointerEnd[0] = end.x, stats_.pointerEnd[1] = end.y, stats_.pointerEnd[2] = end.z;
        std::copy(pointerColour_.begin(), pointerColour_.end(), stats_.pointerColour);
        beam(a, b, -1, 0), beam(a, b, 1, 0), beam(b, a, 1, 1);
        beam(a, b, -1, 0), beam(b, a, 1, 1), beam(b, a, -1, 1);
        if (onDeck && p < 1)
            dot7(1 - p);
        return;
    }
    stats_.pointerShown = true;
    stats_.pointerOnDeck = onDeck;
    // Beam: from the controller, expanded 1.5 px either side per eye, ending a
    // couple of cm short of the surface.
    const Vec3 a = o + d * .03f, b = o + d * std::max(onDeck ? length - .02f : length, .04f);
    // The shader flips the far end's offset, whose direction points back.
    beam(a, b, -1, 0), beam(a, b, 1, 0), beam(b, a, 1, 1);
    beam(a, b, -1, 0), beam(b, a, 1, 1), beam(b, a, -1, 1);
    if (onDeck)
        dot7(1);
}

void DioramaRenderer::drawPointer(const float *viewProjection, int width, int height, bool depth) {
    if (pointerVertices_.empty())
        return;
    glUseProgram(pointerProgram_);
    glUniformMatrix4fv(glGetUniformLocation(pointerProgram_, "viewProjection"), 1, GL_FALSE,
                       viewProjection);
    glUniform2f(glGetUniformLocation(pointerProgram_, "viewportSize"), float(width), float(height));
    glUniform1f(glGetUniformLocation(pointerProgram_, "useDepth"), depth ? 1.f : 0.f);
    if (pointer_.toCraft) {
        glUniform4f(glGetUniformLocation(pointerProgram_, "tint"), pointerColour_[0],
                    pointerColour_[1], pointerColour_[2], pointerLight_);
        glUniform2f(glGetUniformLocation(pointerProgram_, "craftFade"), craftFadeStart_, 1.f);
    } else {
        glUniform4f(glGetUniformLocation(pointerProgram_, "tint"), .55f, .95f, 1.f, 1.f);
        glUniform2f(glGetUniformLocation(pointerProgram_, "craftFade"), 1.f, 0.f);
    }
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, depth_);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(pointerVao_);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(pointerVertices_.size()));
}

bool DioramaRenderer::playfieldPoint(const Ray &ray, float &x, float &y) const {
    const Vec3 o{ray.origin[0], ray.origin[1], ray.origin[2]},
        d{ray.direction[0], ray.direction[1], ray.direction[2]};
    const auto &f = frame_;
    const float denom = dot(d, f.normal);
    if (denom > -1.e-6f) // parallel, or meeting the deck from behind
        return false;
    // Pause menus sit on the HUD plane; everything else is pointed at on the deck.
    const Vec3 centre = f.centre + f.normal * (layout_.pointerOnHud ? placement_.hudPlane() : 0.f);
    const float t = dot(centre - o, f.normal) / denom;
    if (t <= 0)
        return false;
    const Vec3 local = o + d * t - centre;
    const float u = dot(local, f.right) / f.width + .5f, v = .5f - dot(local, f.up) / f.height;
    if (u < 0 || u > 1 || v < 0 || v > 1)
        return false;
    x = u * f.logicalWidth;
    y = v * f.logicalHeight;
    return true;
}

} // namespace grpp::vr
