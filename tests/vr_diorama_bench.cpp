// Desktop offscreen bench for the VR diorama renderer (GRPP_VR). No headset:
// plays a real session to a moment with grid planes and a wave arriving from
// depth, renders both eyes at 2160x2160 from fixed stage-space head poses with a
// 64 mm IPD, writes PNG dumps and side-by-side review images, measures stereo
// disparity from rendered pixels and prints per-eye GPU time from timer queries.
#include "grpp/background.hpp"
#include "grpp/frontend.hpp"
#include "grpp/game.hpp"
#include "vr/diorama_renderer.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <glad/gl.h>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <zlib.h>

using namespace grpp;
using grpp::vr::DioramaPlacement;
using grpp::vr::DioramaRenderer;
using grpp::vr::EyeView;
using grpp::vr::Vec3;

namespace {
constexpr int EyeSize = 2160;
constexpr float Ipd = .064f, Pi = 3.14159265358979f;
void check(bool ok, const std::string &message) {
    if (!ok)
        throw std::runtime_error(message);
}

void writePng(const std::filesystem::path &path, int w, int h, const std::vector<uint8_t> &rgb) {
    std::vector<uint8_t> raw;
    raw.reserve(size_t(w * 3 + 1) * h);
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb.begin() + size_t(y) * w * 3, rgb.begin() + size_t(y + 1) * w * 3);
    }
    uLongf size = compressBound(uLong(raw.size()));
    std::vector<uint8_t> packed(size);
    check(compress2(packed.data(), &size, raw.data(), uLong(raw.size()), 6) == Z_OK, "zlib");
    packed.resize(size);
    std::ofstream out(path, std::ios::binary);
    auto u32 = [&](uint32_t v) {
        const uint8_t b[4]{uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        out.write(reinterpret_cast<const char *>(b), 4);
    };
    auto chunk = [&](const char *type, const std::vector<uint8_t> &data) {
        u32(uint32_t(data.size()));
        uLong crc = crc32(0, reinterpret_cast<const Bytef *>(type), 4);
        if (!data.empty())
            crc = crc32(crc, data.data(), uInt(data.size()));
        out.write(type, 4);
        out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
        u32(uint32_t(crc));
    };
    out.write("\x89PNG\r\n\x1a\n", 8);
    std::vector<uint8_t> header{uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
                                uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h),
                                8, 2, 0, 0, 0};
    chunk("IHDR", header);
    chunk("IDAT", packed);
    chunk("IEND", {});
    check(bool(out), "Cannot write " + path.string());
}

struct Target {
    unsigned texture = 0, framebuffer = 0;
    int size = 0;
    explicit Target(int s) : size(s) {
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "eye target");
    }
    // Bench-only readback, top row first.
    std::vector<uint8_t> read() const {
        std::vector<uint8_t> rgba(size_t(size) * size * 4), rgb(size_t(size) * size * 3);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                for (int c = 0; c < 3; ++c)
                    rgb[(size_t(y) * size + x) * 3 + c] =
                        rgba[(size_t(size - 1 - y) * size + x) * 4 + c];
        return rgb;
    }
};

struct Pose {
    Vec3 head;
    float yaw = 0, pitch = 0; // degrees; yaw positive turns left, pitch positive looks up
};
// Stage-to-eye for an eye offset sideways from the head by `side` metres.
EyeView eyeView(const Pose &pose, float side, float tanHalf, int size, unsigned framebuffer) {
    EyeView v{};
    const float y = pose.yaw * Pi / 180, p = pose.pitch * Pi / 180;
    // Head basis: R = Ry(yaw) * Rx(pitch).
    const Vec3 right{std::cos(y), 0, -std::sin(y)};
    const Vec3 up{std::sin(y) * std::sin(p), std::cos(p), std::cos(y) * std::sin(p)};
    const Vec3 back{std::sin(y) * std::cos(p), -std::sin(p), std::cos(y) * std::cos(p)};
    const Vec3 eye{pose.head.x + right.x * side, pose.head.y + right.y * side,
                   pose.head.z + right.z * side};
    const Vec3 axes[3]{right, up, back};
    for (int r = 0; r < 3; ++r) {
        v.view[0 * 4 + r] = r == 0 ? right.x : r == 1 ? up.x : back.x;
        v.view[1 * 4 + r] = r == 0 ? right.y : r == 1 ? up.y : back.y;
        v.view[2 * 4 + r] = r == 0 ? right.z : r == 1 ? up.z : back.z;
        v.view[3 * 4 + r] = -(axes[r].x * eye.x + axes[r].y * eye.y + axes[r].z * eye.z);
    }
    v.view[15] = 1;
    const float n = .05f, f = 100.f;
    v.projection[0] = 1 / tanHalf;
    v.projection[5] = 1 / tanHalf;
    v.projection[10] = -(f + n) / (f - n);
    v.projection[11] = -1;
    v.projection[14] = -2 * f * n / (f - n);
    v.eyePosition[0] = eye.x, v.eyePosition[1] = eye.y, v.eyePosition[2] = eye.z;
    v.framebuffer = framebuffer;
    v.width = v.height = size;
    return v;
}

struct Timer {
    using GetU64 = void (*)(GLuint, GLenum, GLuint64 *);
    GetU64 result = nullptr;
    bool available = false;
    std::vector<unsigned> queries;
    std::vector<int> owner; // eye per query, -1 when idle
    std::vector<double> samples[2];
    size_t next = 0;
    void init() {
        int count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (int i = 0; i < count; ++i)
            if (std::string(reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, i))) ==
                "GL_EXT_disjoint_timer_query")
                available = true;
        result = reinterpret_cast<GetU64>(SDL_GL_GetProcAddress("glGetQueryObjectui64vEXT"));
        available = available && result;
        if (!available)
            return;
        queries.resize(16);
        owner.assign(16, -1);
        glGenQueries(16, queries.data());
    }
    // Reads finished queries only; never waits on the GPU.
    void collect(bool wait = false) {
        for (size_t i = 0; i < queries.size(); ++i) {
            if (owner[i] < 0)
                continue;
            GLuint ready = 0;
            do
                glGetQueryObjectuiv(queries[i], GL_QUERY_RESULT_AVAILABLE, &ready);
            while (wait && !ready);
            if (!ready)
                continue;
            GLuint64 ns = 0;
            result(queries[i], GL_QUERY_RESULT, &ns);
            samples[owner[i]].push_back(double(ns) / 1.e6);
            owner[i] = -1;
        }
    }
    void begin(int eye) {
        if (!available)
            return;
        collect();
        if (owner[next] >= 0)
            collect(true);
        owner[next] = eye;
        glBeginQuery(0x88BF /* GL_TIME_ELAPSED_EXT */, queries[next]);
    }
    void end() {
        if (!available)
            return;
        glEndQuery(0x88BF);
        next = (next + 1) % queries.size();
    }
};

struct Bench {
    Assets &assets;
    DioramaRenderer renderer;
    Target left{EyeSize}, right{EyeSize};
    Timer timer;
    std::filesystem::path out;
    Bench(Assets &a, std::filesystem::path o)
        : assets(a),
          renderer(a, {}, [](const char *name) {
              return reinterpret_cast<void *>(SDL_GL_GetProcAddress(name));
          }),
          out(std::move(o)) {
        timer.init();
    }
    void frame(const Canvas &canvas, bool original, const Pose &pose, float tanHalf = 1.f,
               bool timed = false) {
        renderer.source(canvas, original, 0);
        renderer.prepareFrame(0);
        for (int eye = 0; eye < 2; ++eye) {
            const auto view = eyeView(pose, (eye ? .5f : -.5f) * Ipd, tanHalf, EyeSize,
                                      eye ? right.framebuffer : left.framebuffer);
            if (timed)
                timer.begin(eye);
            renderer.renderEye(eye, view);
            if (timed)
                timer.end();
        }
    }
    void dump(const std::string &name, bool both = true) {
        const auto l = left.read();
        writePng(out / (name + "-left.png"), EyeSize, EyeSize, l);
        if (!both)
            return;
        const auto r = right.read();
        writePng(out / (name + "-right.png"), EyeSize, EyeSize, r);
        // Side by side at half size: left eye on the left.
        const int h = EyeSize / 2, w = EyeSize;
        std::vector<uint8_t> sbs(size_t(w) * h * 3);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const auto &src = x < h ? l : r;
                const int sx = (x % h) * 2, sy = y * 2;
                for (int c = 0; c < 3; ++c) {
                    int sum = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx)
                            sum += src[(size_t(sy + dy) * EyeSize + sx + dx) * 3 + c];
                    sbs[(size_t(y) * w + x) * 3 + c] = uint8_t(sum / 4);
                }
            }
        writePng(out / (name + "-sbs.png"), w, h, sbs);
    }
};

size_t depthGlyphs(const Canvas &c) {
    size_t n = 0;
    for (const auto &d : c.draws())
        if (d.sheet == -3 && !d.decorative && d.depth > 1.01f && !d.referenceOnly)
            ++n;
    return n;
}

// Brightness-weighted centroid in a pixel window.
std::array<double, 3> centroid(const std::vector<uint8_t> &rgb, int x0, int y0, int x1, int y1) {
    double sx = 0, sy = 0, sw = 0;
    for (int y = std::max(0, y0); y < std::min(EyeSize, y1); ++y)
        for (int x = std::max(0, x0); x < std::min(EyeSize, x1); ++x) {
            const auto *p = &rgb[(size_t(y) * EyeSize + x) * 3];
            const double w = std::max(0, int(p[0]) + p[1] + p[2] - 60);
            sx += w * x;
            sy += w * y;
            sw += w;
        }
    return {sw > 0 ? sx / sw : -1, sw > 0 ? sy / sw : -1, sw};
}
// Where a stage point lands in an eye image (pixels, top row 0).
std::array<double, 2> project(const EyeView &v, Vec3 p) {
    double c[4]{};
    for (int r = 0; r < 4; ++r) {
        double e[4]{};
        for (int k = 0; k < 4; ++k)
            e[k] = v.view[0 * 4 + k] * p.x + v.view[1 * 4 + k] * p.y + v.view[2 * 4 + k] * p.z +
                   v.view[3 * 4 + k];
        for (int k = 0; k < 4; ++k)
            c[r] += v.projection[k * 4 + r] * e[k];
    }
    return {(c[0] / c[3] * .5 + .5) * v.width, (.5 - c[1] / c[3] * .5) * v.height};
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::cout << std::unitbuf;
        check(argc >= 3, "usage: grpp_vr_bench ASSETS OUTPUT");
        const std::filesystem::path out = argv[2];
        std::filesystem::create_directories(out);
        check(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        auto *window =
            SDL_CreateWindow("VR diorama bench", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        check(window, SDL_GetError());
        auto context = SDL_GL_CreateContext(window);
        check(context, SDL_GetError());
        check(gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)), "GL loader");
        std::cout << "[vr-bench] GL " << glGetString(GL_VERSION) << " / "
                  << glGetString(GL_RENDERER) << "\n";
        Assets assets;
        assets.load(argv[1]);
        int failures = 0;
        {
            Bench bench(assets, out);
            DioramaPlacement placement = bench.renderer.placement();
            placement.applyEnvironment();
            bench.renderer.placement(placement);
            const DioramaPlacement base = bench.renderer.placement();

            // A real session: stage 8 with its recipe background, played by a
            // steady pointer, to the busiest moment of glyphs arriving from depth.
            auto game = std::make_unique<Game>(assets);
            game->stageBackgrounds(true);
            game->setNativeRate(true, 6);
            game->deferPresentation(true);
            game->start(8);
            bench.renderer.reloadPages(assets);
            int bestTick = 0;
            size_t best = 0;
            for (int tick = 1; tick <= 1500; ++tick) {
                game->step({180, 270, 0, 0});
                if (tick % 25 == 0 && tick >= 300) {
                    game->renderNative(false, true);
                    const auto n = depthGlyphs(game->canvas());
                    if (n > best) {
                        best = n;
                        bestTick = tick;
                    }
                }
            }
            // Replay to that tick so the canvas is that moment.
            game = std::make_unique<Game>(assets);
            game->stageBackgrounds(true);
            game->setNativeRate(true, 6);
            game->deferPresentation(true);
            game->start(8);
            for (int tick = 1; tick <= bestTick; ++tick)
                game->step({180, 270, 0, 0});
            bench.renderer.reloadPages(assets);
            game->renderNative(false, true);
            const Canvas scene = game->canvas();
            std::cout << "[vr-bench] stage 8 tick " << bestTick << ": " << scene.draws().size()
                      << " draws, " << depthGlyphs(scene) << " glyph beams in depth, grid "
                      << (scene.decorativeGrid().valid ? "valid" : "missing") << "\n";

            const Vec3 seated{0, base.deckHeight, 0};
            struct Shot {
                const char *name;
                Pose pose;
                float pitch;
            };
            const Shot shots[]{
                {"p00-yaw0", {seated, 0, 0}, 0},
                {"p00-yaw+30", {seated, 30, 0}, 0},
                {"p00-yaw-30", {seated, -30, 0}, 0},
                {"p00-side20cm", {{.2f, seated.y, 0}, 0, 0}, 0},
                {"p45-yaw0", {seated, 0, -22.5f}, 45},
                {"p45-side20cm", {{.2f, seated.y, 0}, 0, -22.5f}, 45},
                {"p60-yaw0", {seated, 0, -30}, 60},
            };
            for (const auto &shot : shots) {
                auto p = base;
                p.deckPitch = shot.pitch;
                bench.renderer.placement(p);
                bench.frame(scene, false, shot.pose);
                const auto &s = bench.renderer.stats();
                std::cout << "[vr-bench] " << shot.name << ": beams " << s.beams << " (depth "
                          << s.depthBeams << "), sprite vertices " << s.spriteVertices
                          << ", commands " << s.commands << ", background "
                          << s.nearestBackground << ".." << s.farthestBackground << " m\n";
                bench.dump(shot.name);
            }

            // Side and top views from outside the diorama: the layers really
            // spread out behind the deck, and move toward the viewer over time.
            for (float pitch : {0.f, 45.f}) {
                auto p = base;
                p.deckPitch = pitch;
                bench.renderer.placement(p);
                for (int later = 0; later < 2; ++later) {
                    auto g = std::make_unique<Game>(assets);
                    g->stageBackgrounds(true);
                    g->setNativeRate(true, 6);
                    g->deferPresentation(true);
                    g->start(8);
                    const int ticks = bestTick + later * 30; // 30 native ticks apart
                    for (int tick = 1; tick <= ticks; ++tick)
                        g->step({180, 270, 0, 0});
                    g->renderNative(false, true);
                    const Canvas c = g->canvas();
                    const auto planes = projectGrid(c.decorativeGrid());
                    std::cout << "[vr-bench] pitch " << pitch << " tick " << ticks
                              << " grid plane distances (m behind the deck):";
                    for (const auto &plane : planes) {
                        const float ratio = float(c.decorativeGrid().projection / plane.spacing / 512.);
                        const float d = p.deckDistance * p.deckDepthScale * (ratio - 1) +
                                        p.backgroundGap;
                        std::printf(" %.2f", d);
                    }
                    std::cout << "\n";
                    const std::string suffix = std::string(pitch ? "p45" : "p00") +
                                               (later ? "-t1" : "-t0");
                    // Side: from the right, looking left (-X), level.
                    bench.frame(c, false, {{6.f, 1.2f, -4.f}, 90, 0}, 1.f);
                    bench.dump("side-" + suffix, false);
                    // Top: from above, looking straight down.
                    bench.frame(c, false, {{0, 9.f, -4.f}, 0, -90}, 1.f);
                    bench.dump("top-" + suffix, false);
                }
            }

            // Stars: the splash's warp field through the frontend.
            {
                Frontend frontend(assets, out / "bench-profile.dat");
                for (int i = 0; i < 40; ++i)
                    frontend.step({});
                const Canvas stars = frontend.canvas();
                bench.renderer.placement(base);
                bench.frame(stars, false, {seated, 0, 0});
                std::cout << "[vr-bench] splash: starfield "
                          << (stars.starField().valid ? "valid" : "missing") << ", background "
                          << bench.renderer.stats().nearestBackground << ".."
                          << bench.renderer.stats().farthestBackground << " m\n";
                bench.dump("splash-stars");
                bench.frame(stars, false, {{6.f, 1.2f, -4.f}, 90, 0}, 1.f);
                bench.dump("side-splash-stars", false);
            }

            // Original: the raster on the deck.
            {
                game->renderNative(true, true);
                const Canvas original = game->canvas();
                auto p = base;
                p.deckPitch = 45;
                bench.renderer.placement(p);
                bench.frame(original, true, {seated, 0, -22.5f});
                bench.dump("original-p45");
            }

            // Disparity measured from rendered pixels: one dot on the deck and one
            // on the farthest grid depth, seen from the design eye at yaw 0.
            {
                bench.renderer.placement(base);
                Canvas probe;
                probe.beam(120.5f, 100.5f, 120.5f, 100.5f, 0xffff, 2.f, 2.f);
                probe.beam(120.5f, 220.5f, 120.5f, 220.5f, 0xffff, 2.f, 2.f);
                probe.depthSince(1, 12.f);
                bench.frame(probe, false, {seated, 0, 0});
                const auto l = bench.left.read(), r = bench.right.read();
                bench.dump("disparity-probe");
                const auto &frame = bench.renderer.frame();
                const Vec3 nearPoint = vr::deckPoint(base, frame, 120.5f, 100.5f, 0, false),
                           farPoint = vr::deckPoint(base, frame, 120.5f, 220.5f, 12.f, false);
                const Pose pose{seated, 0, 0};
                const auto lv = eyeView(pose, -Ipd / 2, 1, EyeSize, 0),
                           rv = eyeView(pose, Ipd / 2, 1, EyeSize, 0);
                const double focal = EyeSize / 2.;
                for (int which = 0; which < 2; ++which) {
                    const Vec3 point = which ? farPoint : nearPoint;
                    const auto pl = project(lv, point), pr = project(rv, point);
                    const auto ml = centroid(l, int(pl[0]) - 40, int(pl[1]) - 40, int(pl[0]) + 40,
                                             int(pl[1]) + 40),
                               mr = centroid(r, int(pr[0]) - 40, int(pr[1]) - 40, int(pr[0]) + 40,
                                             int(pr[1]) + 40);
                    const double depth = seated.z - point.z; // along the view axis
                    const double expected = focal * Ipd / depth, measured = ml[0] - mr[0];
                    const bool ok = ml[2] > 0 && mr[2] > 0 && std::abs(measured - expected) < .5 &&
                                    std::abs(ml[1] - mr[1]) < .5;
                    std::printf("[vr-bench] disparity %s at %.3f m: measured %.2f px, expected "
                                "%.2f px (64 mm IPD, %.0f px focal), vertical %.2f px: %s\n",
                                which ? "far grid depth" : "deck", depth, measured, expected,
                                focal, ml[1] - mr[1], ok ? "ok" : "FAIL");
                    failures += !ok;
                }
            }

            // playfieldPoint at every pitch: a ray from the seated head through
            // a known deck point returns that logical point.
            for (float pitch : {0.f, 30.f, 45.f, 60.f}) {
                auto p = base;
                p.deckPitch = pitch;
                bench.renderer.placement(p);
                bench.frame(scene, false, {seated, 0, 0});
                const auto &frame = bench.renderer.frame();
                double worst = 0;
                for (float x : {10.f, 120.f, 230.f})
                    for (float y : {10.f, 160.f, 310.f}) {
                        const Vec3 target = vr::deckPoint(p, frame, x, y, 0, false);
                        Vec3 d{target.x - seated.x, target.y - seated.y, target.z - seated.z};
                        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                        vr::Ray ray{{seated.x, seated.y, seated.z},
                                    {d.x / len, d.y / len, d.z / len}};
                        float hx = -1, hy = -1;
                        if (!bench.renderer.playfieldPoint(ray, hx, hy))
                            worst = 1.e9;
                        else
                            worst = std::max(worst, double(std::hypot(hx - x, hy - y)));
                    }
                vr::Ray away{{seated.x, seated.y, seated.z}, {0, 0, 1}};
                float hx, hy;
                const bool ok = worst < .01 && !bench.renderer.playfieldPoint(away, hx, hy);
                std::printf("[vr-bench] playfieldPoint pitch %.0f: worst error %.5f logical px, "
                            "backward ray missed: %s\n",
                            pitch, worst, ok ? "ok" : "FAIL");
                failures += !ok;
            }

            // Per-eye GPU time at 2160x2160, read from timer queries a few frames
            // later (never a finish per pass).
            for (float pitch : {0.f, 45.f}) {
                auto p = base;
                p.deckPitch = pitch;
                bench.renderer.placement(p);
                bench.timer.samples[0].clear();
                bench.timer.samples[1].clear();
                const auto start = SDL_GetTicksNS();
                const int frames = 60;
                for (int i = 0; i < frames; ++i)
                    bench.frame(scene, false, {seated, 0, pitch ? -22.5f : 0.f}, 1.f, true);
                glFinish();
                const double wall = double(SDL_GetTicksNS() - start) / 1.e6 / frames;
                bench.timer.collect(true);
                if (bench.timer.available) {
                    auto median = [](std::vector<double> v) {
                        std::sort(v.begin(), v.end());
                        return v.empty() ? 0. : v[v.size() / 2];
                    };
                    std::printf("[vr-bench] gpu pitch %.0f: eye=%.2f/%.2f ms (median of %zu/%zu "
                                "timer queries), %.2f ms wall per frame\n",
                                pitch, median(bench.timer.samples[0]),
                                median(bench.timer.samples[1]), bench.timer.samples[0].size(),
                                bench.timer.samples[1].size(), wall);
                } else
                    std::printf("[vr-bench] gpu pitch %.0f: no GL_EXT_disjoint_timer_query; %.2f "
                                "ms wall per two-eye frame\n",
                                pitch, wall);
            }
        }
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        std::cout << (failures ? "[vr-bench] FAILED\n" : "[vr-bench] passed\n");
        return failures ? 1 : 0;
    } catch (const std::exception &e) {
        std::cerr << "[vr-bench] " << e.what() << "\n";
        return 1;
    }
}
