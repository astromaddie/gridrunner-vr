#include "vr/diorama_renderer.hpp"
#include "grpp/background.hpp"
#include "grpp/phosphor.hpp"
#include "neon_shaders.hpp"
#include <algorithm>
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
 if(info.z>0.5)for(int i=0;i<4;++i)if(dot(clipPlanes[i].xyz,worldPosition)+clipPlanes[i].w<0.0)discard;
 int mode=int(info.x+0.5);float opacity=info.y;
 beamCoverage=vec4(0);
 if(mode==4){float b=clamp((127.0-203.0/256.0*(159.5-abs(uv.y-159.5)))/255.0,0.0,1.0);outputColor=vec4(encodeLight(vec3(0,0,b)),1);beamCoverage.a=1.0;return;}
 if(mode==3){float a=0.0;for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)a+=maskAt(uv+vec2(float(x),float(y))*sampleStep);outputColor=vec4(encodeLight(foreground.rgb*a*(0.30/9.0)),0.0);return;}
 if(mode==2){outputColor=vec4(encodePremultiplied(foreground.rgb,foreground.a),foreground.a);beamCoverage.a=foreground.a;return;}
 vec4 c=texture(image,clamp(uv,uvBounds.xy,uvBounds.zw));
 if(mode==0){outputColor=vec4(encodeLight(c.rgb),1.0);beamCoverage.a=1.0;return;}
 vec3 rgb=foreground.a>0.5?foreground.rgb*c.a:c.rgb;
 float a=c.a;
 if(background.a>0.5){rgb+=background.rgb*(1.0-c.a);a=1.0;}
 outputColor=vec4(encodePremultiplied(rgb,a)*opacity,a*opacity);
 beamCoverage.a=a*opacity;
})";
// One instance per beam: both endpoints in stage space, projected per eye and
// expanded into the same screen-space capsule the flat BeamMesh builds. Width is
// constant in angle (a vector monitor draws every line alike), set from the
// playfield's angular size so the playfield reads like the flat game.
const char *beamVertexSource3d = R"(#version 300 es
precision highp float;
layout(location=0) in vec3 endA;layout(location=1) in vec3 endB;layout(location=2) in vec4 tint;
layout(location=3) in vec4 ramp;layout(location=4) in vec4 style;
uniform mat4 viewProjection;uniform mat4 inverseViewProjection;uniform vec2 viewportSize;
uniform float beamScale;uniform float intensity;uniform vec3 deckNormal;
out vec2 strokeLocal;out vec2 strokeBeam;out vec4 strokeTint;out vec4 worldH;
flat out vec4 strokeRamp;flat out vec4 beamStyle;flat out float clipEnabled;
void main(){
 vec4 ca=viewProjection*vec4(endA,1.0),cb=viewProjection*vec4(endB,1.0);
 if(ca.w<0.05||cb.w<0.05){gl_Position=vec4(2,2,2,1);return;}
 vec2 pa=(ca.xy/ca.w*0.5+0.5)*viewportSize,pb=(cb.xy/cb.w*0.5+0.5)*viewportSize;
 float w=clamp(style.x*beamScale,0.35,16.0),radius=min(64.0,max(2.0,w*style.z*2.0));
 vec2 d=pb-pa;float len=length(d);vec2 u=len>1.e-6?d/len:vec2(1,0),n=vec2(-u.y,u.x);
 int k=gl_VertexID;int corner=(k==0||k==5)?0:k==1?1:(k==2||k==3)?2:3;
 float lu=(corner==1||corner==2)?len+radius:-radius,lv=corner>=2?radius:-radius;
 vec2 ndc=(pa+u*lu+n*lv)/viewportSize*2.0-1.0;
 gl_Position=vec4(ndc,0,1);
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
std::string beamFragment3d() {
    std::string s = beamFragmentSource;
    auto replace = [&](const std::string &from, const std::string &to) {
        const auto pos = s.find(from);
        if (pos == std::string::npos)
            throw std::logic_error("Beam fragment layout changed");
        s.replace(pos, from.size(), to);
    };
    replace("uniform vec4 beamStyle;", "flat in vec4 beamStyle;in vec4 worldH;flat in float "
                                       "clipEnabled;uniform vec4 clipPlanes[4];");
    replace("void main(){", "void main(){\n if(clipEnabled>0.5){vec3 p=worldH.xyz/worldH.w;for(int "
                            "i=0;i<4;++i)if(dot(clipPlanes[i].xyz,p)+clipPlanes[i].w<0.0)discard;}");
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
    repair();
}
void DioramaPlacement::repair() {
    auto fix = [](float &v, float lo, float hi, float fallback) {
        v = std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    fix(deckDistance, .5f, 5.f, 1.5f);
    fix(deckHeight, .3f, 2.5f, 1.2f);
    fix(deckWidth, .2f, 4.f, .9f);
    fix(deckDepthScale, .02f, 2.f, .3f);
    fix(deckPitch, 0.f, 80.f, 0.f);
    fix(hudLift, 0.f, .2f, .03f);
    fix(backgroundGap, 0.f, 1.f, .05f);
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
Vec3 deckPoint(const DioramaPlacement &p, const DeckFrame &f, float x, float y, float depth,
               bool background, bool hud) {
    const Vec3 onDeck = f.centre + f.right * ((x / f.logicalWidth - .5f) * f.width) +
                        f.up * ((.5f - y / f.logicalHeight) * f.height);
    if (hud)
        return onDeck + f.normal * p.hudLift;
    if (depth <= 0 && !background)
        return onDeck;
    // Each layer keeps its centre-eye picture: points move along the ray from the
    // design eye, to deck_distance * (1 + deck_depth_scale * (ratio - 1)).
    const float ratio = std::max(depth, 1.f);
    const float distance = p.deckDistance * (1.f + p.deckDepthScale * (ratio - 1.f)) +
                           (background ? p.backgroundGap : 0.f);
    return f.designEye + (onDeck - f.designEye) * (distance / p.deckDistance);
}

DioramaRenderer::DioramaRenderer(const Assets &assets, DioramaPlacement placement, Loader loader)
    : assets_(assets), placement_(placement) {
    if (!glad_glVertexAttribDivisor && loader)
        glad_glVertexAttribDivisor =
            reinterpret_cast<PFNGLVERTEXATTRIBDIVISORPROC>(loader("glVertexAttribDivisor"));
    if (!glad_glVertexAttribDivisor || !glad_glDrawArraysInstanced)
        throw std::runtime_error("Diorama renderer needs GLES 3.0 instancing entry points");
    placement_.repair();
    frame_ = deckFrame(placement_, LogicalWidth, LogicalHeight);
    spritePrograms_[0] = link(spriteVertexSource, spriteFragmentSource);
    std::string encoded = spriteFragmentSource;
    encoded.insert(encoded.find('\n') + 1, "#define PHOSPHOR_COLOR\n");
    spritePrograms_[1] = link(spriteVertexSource, encoded.c_str());
    for (auto p : spritePrograms_) {
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "image"), 0);
        glUniform1f(glGetUniformLocation(p, "radianceScale"),
                    p == spritePrograms_[1] ? RadianceEncodingScale : 1.f);
    }
    const auto fragment = beamFragment3d();
    beamProgram_ = link(beamVertexSource3d, fragment.c_str());
    glUseProgram(beamProgram_);
    glUniform4f(glGetUniformLocation(beamProgram_, "phosphorResponse"), PointBoost,
                IntersectionBoost, MaximumWhitening, RadianceEncodingScale);
    glUniform1i(glGetUniformLocation(beamProgram_, "roundCull"), 1);
    glUniform1f(glGetUniformLocation(beamProgram_, "intensity"), BeamIntensity);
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
    glGenVertexArrays(1, &beamVao_);
    glGenBuffers(1, &beamBuffer_);
    glBindVertexArray(beamVao_);
    glBindBuffer(GL_ARRAY_BUFFER, beamBuffer_);
    for (unsigned i = 0; i < 5; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i, 1);
    }
    glGenVertexArrays(1, &resolveVao_);
    glBindVertexArray(0);
    glGenTextures(int(pages_.size()), pages_.data());
    glGenTextures(1, &rasterTexture_);
    glGenTextures(1, &radiance_);
    glGenTextures(1, &coverage_);
    glGenFramebuffers(1, &accumulation_);
    reloadPages(assets);
}
DioramaRenderer::~DioramaRenderer() {
    for (auto p : spritePrograms_)
        glDeleteProgram(p);
    glDeleteProgram(beamProgram_);
    glDeleteProgram(resolveProgram_);
    const unsigned buffers[]{spriteBuffer_, beamBuffer_};
    glDeleteBuffers(2, buffers);
    const unsigned arrays[]{spriteVao_, beamVao_, resolveVao_};
    glDeleteVertexArrays(3, arrays);
    glDeleteTextures(int(pages_.size()), pages_.data());
    const unsigned textures[]{rasterTexture_, radiance_, coverage_};
    glDeleteTextures(3, textures);
    glDeleteFramebuffers(1, &accumulation_);
}
void DioramaRenderer::placement(const DioramaPlacement &placement) {
    placement_ = placement;
    placement_.repair();
}
void DioramaRenderer::source(const Canvas &canvas, bool original, double decorativeFrameOffset) {
    source_ = &canvas;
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

void DioramaRenderer::prepareFrame(double) {
    beams_.clear();
    sprites_.clear();
    commands_.clear();
    stats_ = {};
    if (!source_)
        return;
    build(*source_);
    source_ = nullptr;
    // One upload per frame for everything both eyes draw.
    glBindBuffer(GL_ARRAY_BUFFER, spriteBuffer_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sprites_.size() * sizeof(SpriteVertex)),
                 sprites_.empty() ? nullptr : sprites_.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, beamBuffer_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(beams_.size() * sizeof(BeamInstance)),
                 beams_.empty() ? nullptr : beams_.data(), GL_STREAM_DRAW);
    stats_.beams = beams_.size();
    stats_.spriteVertices = sprites_.size();
    stats_.commands = commands_.size();
}

void DioramaRenderer::build(const Canvas &src) {
    frame_ = deckFrame(placement_, src.width(), src.height());
    // Four planes through the design eye and the playfield edges: every layer
    // stays inside the box the flat screen showed, at any head position.
    const auto &f = frame_;
    const Vec3 corners[4]{f.centre + f.right * (-f.width / 2) + f.up * (f.height / 2),
                          f.centre + f.right * (f.width / 2) + f.up * (f.height / 2),
                          f.centre + f.right * (f.width / 2) + f.up * (-f.height / 2),
                          f.centre + f.right * (-f.width / 2) + f.up * (-f.height / 2)};
    for (int i = 0; i < 4; ++i) {
        Vec3 n = normalize(cross(corners[i] - f.designEye, corners[(i + 1) % 4] - f.designEye));
        if (dot(n, f.centre - f.designEye) < 0)
            n = n * -1.f;
        // Half a logical pixel of slack keeps edge beams whole, like the flat scissor.
        const float slack = .5f * f.width / f.logicalWidth;
        clipPlanes_[size_t(i * 4)] = n.x;
        clipPlanes_[size_t(i * 4 + 1)] = n.y;
        clipPlanes_[size_t(i * 4 + 2)] = n.z;
        clipPlanes_[size_t(i * 4 + 3)] = -dot(n, f.designEye) + slack;
    }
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
                Kind::Sprites, rasterTexture_, false);
        return;
    }
    Canvas sampled;
    const Canvas *c = &src;
    if (src.decorativeGrid().valid || src.starField().valid) {
        // Compact 3: CPU ramps that match the GPU grid's look, one plane per depth.
        sampled = resampleDecoration(src, offset_, 3);
        c = &sampled;
    }
    if (c->clearColor()) {
        SpriteVertex style{};
        const auto ink = colour(c->clearColor(), true);
        std::copy(ink.begin(), ink.end(), style.foreground);
        style.info[0] = 2;
        style.info[1] = 1;
        const float lw = float(c->width()), lh = float(c->height());
        addQuad({{{0, 0}, {lw, 0}, {lw, lh}, {0, lh}}}, {0, 0, 1, 0, 1, 1, 0, 1}, style,
                Kind::Sprites, pages_[0], false);
    }
    const auto &stars = c->starField();
    const auto &draws = c->draws();
    stats_.nearestBackground = 1.e9f;
    for (size_t i = 0; i < draws.size(); ++i) {
        const auto &d = draws[i];
        if (d.referenceOnly || d.sheet == -4 || d.sheet == -2)
            continue;
        const bool hud = d.hudAnchor != HudAnchor::None;
        if (d.sheet == -3) {
            const bool star = stars.valid && i >= stars.first && i < stars.last;
            Draw beam = d;
            // Far stars fade in over the last quarter of their travel, so the
            // wrap back to the far end never pops. Grid planes already shade
            // their farthest plane darkest.
            if (star && d.depth > 0)
                beam.energy *= std::clamp((12.f - d.depth) / 3.f, 0.f, 1.f);
            addBeam(beam, d.decorative || star, hud);
        } else
            addSprite(d, hud);
    }
    if (stats_.nearestBackground > 1.e8f)
        stats_.nearestBackground = 0;
}

void DioramaRenderer::addBeam(const Draw &d, bool background, bool hud) {
    const bool point = d.x == d.endX && d.y == d.endY,
               gridDot = d.decorative && d.patternedBeam && point;
    const int profile = gridDot ? 2 : d.patternedBeam ? 1 : 0;
    const auto c = expand565(d.rampSteps ? d.rampEndColor : d.color, false);
    const float energy = d.energy * (gridDot ? 2.5f : 1.f);
    if (std::max({c.r, c.g, c.b}) == 0 || energy <= 0)
        return;
    BeamInstance b{};
    const bool layered = background || d.depth > 0;
    const Vec3 a = deckPoint(placement_, frame_, d.x, d.y, d.depth, background, hud),
               e = deckPoint(placement_, frame_, d.endX, d.endY, d.depth, background, hud);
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
    b.style[3] = hud ? 0.f : 1.f;
    if (layered && !hud) {
        const Vec3 v = a - frame_.designEye;
        const float distance = std::sqrt(dot(v, v));
        if (background) {
            stats_.nearestBackground = std::min(stats_.nearestBackground, distance);
            stats_.farthestBackground = std::max(stats_.farthestBackground, distance);
        } else
            ++stats_.depthBeams;
    }
    if (commands_.empty() || commands_.back().kind != Kind::Beams)
        commands_.push_back({Kind::Beams, 0, beams_.size(), 0});
    beams_.push_back(b);
    ++commands_.back().count;
}

void DioramaRenderer::addQuad(const std::array<std::array<float, 2>, 4> &logical,
                              const std::array<float, 8> &uv, const SpriteVertex &style, Kind kind,
                              unsigned texture, bool hud) {
    if (commands_.empty() || commands_.back().kind != kind || commands_.back().texture != texture)
        commands_.push_back({kind, texture, sprites_.size(), 0});
    for (int k : {0, 1, 2, 0, 2, 3}) {
        SpriteVertex v = style;
        const Vec3 p = deckPoint(placement_, frame_, logical[size_t(k)][0], logical[size_t(k)][1],
                                 0, false, hud);
        v.position[0] = p.x, v.position[1] = p.y, v.position[2] = p.z;
        v.uv[0] = uv[size_t(k * 2)];
        v.uv[1] = uv[size_t(k * 2 + 1)];
        v.info[2] = hud ? 0.f : 1.f;
        sprites_.push_back(v);
    }
    commands_.back().count += 6;
}

void DioramaRenderer::addSprite(const Draw &source, bool hud) {
    Draw d = source;
    const float lw = float(frame_.logicalWidth), lh = float(frame_.logicalHeight);
    SpriteVertex style{};
    if (d.sheet == -1 && !d.smoothIntro) {
        const auto ink = colour(d.color, true, d.opacity);
        std::copy(ink.begin(), ink.end(), style.foreground);
        style.foreground[3] = d.opacity;
        style.info[0] = 2;
        style.info[1] = 1;
        addQuad({{{d.x, d.y}, {d.x + d.width, d.y}, {d.x + d.width, d.y + d.height},
                  {d.x, d.y + d.height}}},
                {0, 0, 1, 0, 1, 1, 0, 1}, style, Kind::Sprites, pages_[0], hud);
        return;
    }
    if (d.smoothIntro) {
        style.info[0] = 4;
        style.info[1] = 1;
        const float v0 = -d.y / d.height, v1 = (lh - d.y) / d.height;
        addQuad({{{0, 0}, {lw, 0}, {lw, lh}, {0, lh}}}, {0, v0, 1, v0, 1, v1, 0, v1}, style,
                Kind::Sprites, pages_[0], hud);
        return;
    }
    if (d.sheet < 0 || size_t(d.sheet) >= pages_.size())
        return;
    const auto &page = assets_.page(size_t(d.sheet));
    const float tw = float(page.width), th = float(page.height);
    if (tw <= 0 || th <= 0)
        return;
    const float u0 = d.source.x / tw, v0 = d.source.y / th,
                u1 = (d.source.x + d.source.width) / tw, v1 = (d.source.y + d.source.height) / th;
    style.uvBounds[0] = u0 + .5f / (tw * 3);
    style.uvBounds[1] = v0 + .5f / (th * 3);
    style.uvBounds[2] = u1 - .5f / (tw * 3);
    style.uvBounds[3] = v1 - .5f / (th * 3);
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
    if (d.silhouette) {
        SpriteVertex glow = style;
        glow.info[0] = 3;
        glow.info[1] = 1;
        glow.step[0] = 1.5f / tw;
        glow.step[1] = 1.5f / th;
        const float gu = 2 / tw, gv = 2 / th;
        addQuad(corners(2), {u0 - gu, v0 - gv, u1 + gu, v0 - gv, u1 + gu, v1 + gv, u0 - gu, v1 + gv},
                glow, Kind::Glow, pages_[size_t(d.sheet)], hud);
    }
    style.info[0] = d.paint.keyed ? 1.f : 0.f;
    style.info[1] = d.opacity * (d.silhouette ? .55f : 1.f);
    addQuad(corners(0), {u0, v0, u1, v0, u1, v1, u0, v1}, style, Kind::Sprites,
            pages_[size_t(d.sheet)], hud);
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
    glBindFramebuffer(GL_FRAMEBUFFER, accumulation_);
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
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, view.framebuffer);
        glViewport(0, 0, view.width, view.height);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    // Lines keep the angular width they'd have on a flat screen the size of the
    // playfield: 2 px per 720 px of playfield height.
    const float focal = view.projection[5] * view.height * .5f;
    const float beamScale = focal * frame_.height / placement_.deckDistance / 720.f;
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
    glUniform3f(glGetUniformLocation(beamProgram_, "deckNormal"), frame_.normal.x,
                frame_.normal.y, frame_.normal.z);
    glUniform4fv(glGetUniformLocation(beamProgram_, "clipPlanes"), 4, clipPlanes_.data());
    glActiveTexture(GL_TEXTURE0);
    unsigned program = 0;
    for (const auto &command : commands_) {
        if (command.kind == Kind::Beams) {
            if (program != beamProgram_)
                glUseProgram(program = beamProgram_);
            glBindVertexArray(beamVao_);
            glBindBuffer(GL_ARRAY_BUFFER, beamBuffer_);
            const size_t base = command.first * sizeof(BeamInstance);
            const int sizes[5]{3, 3, 4, 4, 4};
            size_t offset = base;
            for (unsigned i = 0; i < 5; ++i) {
                glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(BeamInstance),
                                      reinterpret_cast<void *>(offset));
                offset += size_t(sizes[i]) * sizeof(float);
            }
            glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE);
            glDrawArraysInstanced(GL_TRIANGLES, 0, 6, GLsizei(command.count));
            continue;
        }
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
    glBindVertexArray(0);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

bool DioramaRenderer::playfieldPoint(const Ray &ray, float &x, float &y) const {
    const Vec3 o{ray.origin[0], ray.origin[1], ray.origin[2]},
        d{ray.direction[0], ray.direction[1], ray.direction[2]};
    const auto &f = frame_;
    const float denom = dot(d, f.normal);
    if (denom > -1.e-6f) // parallel, or meeting the deck from behind
        return false;
    const float t = dot(f.centre - o, f.normal) / denom;
    if (t <= 0)
        return false;
    const Vec3 local = o + d * t - f.centre;
    const float u = dot(local, f.right) / f.width + .5f, v = .5f - dot(local, f.up) / f.height;
    if (u < 0 || u > 1 || v < 0 || v > 1)
        return false;
    x = u * f.logicalWidth;
    y = v * f.logicalHeight;
    return true;
}

} // namespace grpp::vr
