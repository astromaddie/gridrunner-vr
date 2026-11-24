// Desktop offscreen bench for the VR diorama renderer (GRPP_VR). No headset:
// plays a real session to a busy mid-wave moment, shows the whole world on the
// deck with effects lifted off it and the tunnel coming through it, renders both eyes at 2160x2160 from fixed stage-space head poses with a
// 64 mm IPD, writes PNG dumps and side-by-side review images, measures stereo
// disparity from rendered pixels and prints per-eye GPU time from timer queries.
#include "grpp/background.hpp"
#include "grpp/frontend.hpp"
#include "grpp/game.hpp"
#include "grpp/options_menu.hpp"
#include "vr/diorama_renderer.hpp"
#ifdef GRPP_VR_TRAIL_LAYER
#include "audio.hpp"
#endif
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

// GRPP_BENCH_ROUND_ONLY=1: only the trail, sequence, pointer and sound section
// renders (a quick look while tuning; the other checks don't count then).
bool roundOnly = false, roundActive = false;
bool skipRender() { return roundOnly && !roundActive; }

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
               bool timed = false, const vr::DeckLayout &layout = {}) {
        renderer.source(canvas, original, 0, layout);
        if (skipRender()) {
            renderer.prepareFrame(0);
            return;
        }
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
        if (skipRender())
            return;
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
        roundOnly = std::getenv("GRPP_BENCH_ROUND_ONLY") != nullptr;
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
            {
                const float h = base.deckWidth * 640.f / 480.f;
                std::printf("[vr-bench] deck %.2f x %.2f m at %.2f m: %.1f deg wide (+-%.1f), %.1f "
                            "deg tall (+-%.1f); HUD plane %.2f m, effects reach %.2f/%.2f/%.2f m "
                            "(small/medium/large)\n",
                            base.deckWidth, h, base.deckDistance,
                            2 * std::atan(base.deckWidth / 2 / base.deckDistance) * 180 / Pi,
                            std::atan(base.deckWidth / 2 / base.deckDistance) * 180 / Pi,
                            2 * std::atan(h / 2 / base.deckDistance) * 180 / Pi,
                            std::atan(h / 2 / base.deckDistance) * 180 / Pi, base.hudPlane(),
                            base.effectReach(1), base.effectReach(2), base.effectReach(3));
            }

            // A real session on stage 8, the ship swept around the world and the
            // zapper fired now and then, to the busiest mid-wave moment for
            // effects and things in front of the playfield.
            auto makeGame = [&]() {
                auto g = std::make_unique<Game>(assets);
                g->stageBackgrounds(true);
                g->setNativeRate(true, 6);
                g->deferPresentation(true);
                g->start(8);
                return g;
            };
            auto input = [](int tick) {
                const int x = 120 + int(100 * std::sin(tick * .004)),
                          y = 240 + int(60 * std::sin(tick * .0023));
                const uint32_t held = tick % 1400 < 30 ? 0x20u : 0u;
                return LogicalInput{x, y, held, held};
            };
            auto lifted = [](const Canvas &c) {
                size_t effects = 0, forward = 0;
                for (const auto &d : c.draws()) {
                    if (d.referenceOnly)
                        continue;
                    effects += d.vrLayer >= VrLayer::Effect1 && d.vrLayer <= VrLayer::Effect3;
                    // Inside the world only, so the moment chosen doesn't depend on
                    // how far past its edges the world view draws.
                    forward += d.sheet == -3 && !d.decorative && d.depth > 0 && d.depth < 1 &&
                               d.x >= 0 && d.y >= 0 && d.x <= c.width() && d.y <= c.height();
                }
                return std::pair<size_t, size_t>{effects, forward};
            };
            int bestTick = 0;
            size_t best = 0;
            {
                auto g = makeGame();
                for (int tick = 1; tick <= 3600; ++tick) {
                    g->step(input(tick));
                    if (tick % 20 == 0 && tick >= 700 && g->phase() == GamePhase::Playing &&
                        g->player().transitionTicks == 0) {
                        g->renderNative(false, false);
                        const auto [effects, forward] = lifted(g->worldCanvas());
                        if (effects * 8 + forward > best) {
                            best = effects * 8 + forward;
                            bestTick = tick;
                        }
                    }
                }
            }
            auto gameAt = [&](int ticks) {
                auto g = makeGame();
                for (int tick = 1; tick <= ticks; ++tick)
                    g->step(input(tick));
                g->renderNative(false, false);
                return g;
            };
            auto game = gameAt(bestTick);
            bench.renderer.reloadPages(assets);
            const Canvas world = game->worldCanvas();
            const auto layout = vr::worldLayout(game->player().worldWidth(),
                                                game->player().worldHeight(),
                                                game->canvas().height());
            {
                const auto [effects, forward] = lifted(world);
                std::cout << "[vr-bench] stage 8 tick " << bestTick << ": world " << world.width()
                          << "x" << world.height() << ", " << world.draws().size() << " draws, "
                          << effects << " effect draws, " << forward
                          << " glyph beams in front, grid "
                          << (world.decorativeGrid().valid ? "valid" : "missing") << "\n";
            }

            const Vec3 seated{0, base.deckHeight, 0};
            struct Shot {
                const char *name;
                Pose pose;
                float pitch;
            };
            const Shot shots[]{
                {"world-p00-yaw0", {seated, 0, 0}, 0},
                {"world-p00-yaw+30", {seated, 30, 0}, 0},
                {"world-p00-side20cm", {{.2f, seated.y, 0}, 0, 0}, 0},
                {"world-p45-yaw0", {seated, 0, -22.5f}, 45},
                {"world-p45-side20cm", {{.2f, seated.y, 0}, 0, -22.5f}, 45},
            };
            for (const auto &shot : shots) {
                auto p = base;
                p.deckPitch = shot.pitch;
                bench.renderer.placement(p);
                bench.frame(world, false, shot.pose, 1.f, false, layout);
                const auto &s = bench.renderer.stats();
                std::cout << "[vr-bench] " << shot.name << ": beams " << s.beams << " (glyphs behind "
                          << s.depthBeams << ", in front " << s.forwardBeams << ", grid dots "
                          << s.gridDots << ", grid ramps " << s.gridRamps << "), effect draws "
                          << s.effectDraws << ", sprite vertices " << s.spriteVertices
                          << ", commands " << s.commands << ", background "
                          << s.nearestBackground << ".." << s.farthestBackground
                          << " m, nearest in front " << s.nearestForward << " m\n";
                bench.dump(shot.name);
            }

            // Side views from outside: layers behind the deck and in front of it.
            for (float pitch : {0.f, 45.f}) {
                auto p = base;
                p.deckPitch = pitch;
                bench.renderer.placement(p);
                const std::string suffix = pitch ? "p45" : "p00";
                bench.frame(world, false, {{6.f, 1.2f, -3.f}, 90, 0}, 1.f, false, layout);
                bench.dump("side-" + suffix, false);
                bench.frame(world, false, {{0, 9.f, -3.f}, 0, -90}, 1.f, false, layout);
                bench.dump("top-" + suffix, false);
                // Close side view of the deck and the space in front of it.
                bench.frame(world, false, {{2.2f, 1.2f, -1.f}, 90, 0}, .6f, false, layout);
                bench.dump("side-near-" + suffix, false);
            }

            Canvas burstWorld;
            // Effects in depth: find a craft break-up, an enemy shatter and a
            // reward burst in a long session, and show each particle at its own
            // depth (side views a few ticks apart, eye pairs). Lift per draw is
            // read back from the draws and the placement, so the numbers are the
            // ones the renderer used.
            {
                bench.renderer.placement(base);
                struct Moment {
                    const char *name;
                    int tick = 0;
                    size_t score = 0;
                };
                // Reward bursts (drawing 5) have no constructor in this source, so
                // the small class is shown by an impact ring instead.
                Moment moments[3]{{"craft-breakup"}, {"enemy-shatter"}, {"impact-ring"}};
                auto classify = [](const Canvas &c, bool dying) {
                    std::array<size_t, 3> n{};
                    for (const auto &d : c.draws()) {
                        if (d.referenceOnly)
                            continue;
                        if (dying && d.vrLayer == VrLayer::Effect3 && d.sheet >= 0)
                            ++n[0];
                        if (d.vrLayer == VrLayer::Effect2 && d.sheet >= 0 && d.vrLift > 0)
                            ++n[1];
                        if (d.vrLayer == VrLayer::Effect1 && d.sheet == -3 && d.vrLift > 0)
                            ++n[2];
                    }
                    return n;
                };
                {
                    // effects-trace.txt: tick, dying, then per class (small, medium,
                    // large) beams/sprites and the largest lift share.
                    std::FILE *trace = std::fopen((out / "effects-trace.txt").string().c_str(), "w");
                    auto g = makeGame();
                    int deathStart = -1;
                    for (int tick = 1; tick <= 14000; ++tick) {
                        g->step(input(tick));
                        const bool dying = g->player().transitionTicks < 0 &&
                                           !g->player().reverseTransition;
                        if (dying && deathStart < 0)
                            deathStart = tick;
                        if (!dying)
                            deathStart = -1;
                        if (tick % 3 || tick < 300)
                            continue;
                        g->renderNative(false, false);
                        const auto n = classify(g->worldCanvas(), dying);
                        if (trace) {
                            // Per class: draws (beams, sprites) and the largest share.
                            std::array<int, 6> count{};
                            std::array<float, 3> top{};
                            for (const auto &d : g->worldCanvas().draws())
                                if (!d.referenceOnly && d.vrLayer >= VrLayer::Effect1 &&
                                    d.vrLayer <= VrLayer::Effect3) {
                                    const int k = int(d.vrLayer) - int(VrLayer::Effect1);
                                    ++count[size_t(k * 2 + (d.sheet >= 0))];
                                    top[size_t(k)] = std::max(top[size_t(k)],
                                                              std::max(d.vrLift, d.vrLiftEnd));
                                }
                            if (count[0] + count[1] + count[2] + count[3] + count[4] + count[5])
                                std::fprintf(trace, "%d %d %d/%d %.2f %d/%d %.2f %d/%d %.2f\n",
                                             tick, int(dying), count[0], count[1], top[0], count[2],
                                             count[3], top[1], count[4], count[5], top[2]);
                        }
                        // The break-up a little way in, the others at their busiest.
                        if (dying && moments[0].tick == 0 && tick - deathStart >= 12 && n[0] > 0) {
                            moments[0].tick = tick;
                            moments[0].score = n[0];
                        }
                        for (int k = 1; k < 3; ++k)
                            if (n[size_t(k)] > moments[k].score) {
                                moments[k].score = n[size_t(k)];
                                moments[k].tick = tick;
                            }
                    }
                    if (trace)
                        std::fclose(trace);
                }
                const vr::DeckFrame *frame = nullptr;
                for (const auto &m : moments) {
                    if (!m.tick) {
                        std::printf("[vr-bench] effects in depth: no %s found: FAIL\n", m.name);
                        ++failures;
                        continue;
                    }
                    auto g = gameAt(m.tick);
                    const Canvas first = g->worldCanvas();
                    if (m.name[0] == 'c')
                        burstWorld = first;
                    // Where the burst is: the centre of its class's draws.
                    const VrLayer want = m.name[0] == 'c'   ? VrLayer::Effect3
                                         : m.name[0] == 'e' ? VrLayer::Effect2
                                                            : VrLayer::Effect1;
                    const int effectClass = int(want) - int(VrLayer::Effect1) + 1;
                    double cx = 0, cy = 0, count = 0;
                    for (const auto &d : first.draws())
                        if (!d.referenceOnly && d.vrLayer == want) {
                            cx += d.x;
                            cy += d.y;
                            ++count;
                        }
                    cx /= std::max(count, 1.);
                    cy /= std::max(count, 1.);
                    bench.frame(first, false, {seated, 0, 0}, 1.f, false, layout);
                    frame = &bench.renderer.frame();
                    const Vec3 at = vr::deckPoint(base, *frame, float(cx), float(cy), 0, false);
                    for (int step = 0; step <= 2; ++step) {
                        if (step) {
                            for (int k = 0; k < 18; ++k)
                                g->step(input(m.tick + (step - 1) * 18 + k + 1));
                            g->renderNative(false, false);
                        }
                        const Canvas c = g->worldCanvas();
                        // Lift of every draw in the class, in metres.
                        std::vector<float> lifts;
                        for (const auto &d : c.draws())
                            if (!d.referenceOnly && d.vrLayer == want)
                                lifts.push_back(
                                    base.effectReach(effectClass) *
                                    std::max(d.vrLift, d.vrLiftEnd));
                        std::sort(lifts.begin(), lifts.end());
                        const auto pick = [&](double q) {
                            return lifts.empty() ? 0.f
                                                 : lifts[size_t(q * double(lifts.size() - 1))];
                        };
                        bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                        const auto &s = bench.renderer.stats();
                        const std::string tag = std::string("burst-") + m.name + "-t" +
                                                std::to_string(step * 18);
                        std::printf("[vr-bench] %s tick %d+%d: %zu draws, lift min %.3f, median "
                                    "%.3f, 90%% %.3f, max %.3f m; nearest effect %.3f m from the "
                                    "design eye (near fade %.2f)\n",
                                    m.name, m.tick, step * 18, lifts.size(), pick(0), pick(.5),
                                    pick(.9), pick(1), s.nearestEffect, base.nearFade);
                        const bool behindFade =
                            s.nearestEffect == 0 || s.nearestEffect >= base.nearFade + .1f - 1.e-4f;
                        failures += !behindFade;
                        if (!behindFade)
                            std::printf("[vr-bench] %s: nearer than the near fade allows: FAIL\n",
                                        m.name);
                        bench.dump(tag + "-yaw0");
                        // Close side view: from the right, level with the burst,
                        // between the deck and the face.
                        bench.frame(c, false, {{at.x + 1.1f, at.y, -1.05f}, 90, 0}, .55f, false,
                                    layout);
                        bench.dump(tag + "-side", false);
                        if (step == 0) {
                            bench.frame(c, false, {{.2f, seated.y, 0}, 0, 0}, 1.f, false, layout);
                            bench.dump(tag + "-side20cm");
                        }
                    }
                }
            }

            // The craft's own sequences (drawing 9) across the whole world: its
            // death, its exit at a stage clear and its warp-in, followed frame by
            // frame. For each, how far its pieces get past the old phone-sized
            // view (240x320 at the camera) and how far they come forward.
            {
                bench.renderer.placement(base);
                struct Sequence {
                    const char *name;
                    int start = 0;
                };
                Sequence sequences[3]{{"death"}, {"exit"}, {"warp-in"}};
                // The exit needs a stage clear: stage 1 gets there in this session
                // when stage 8 doesn't.
                int exitStage = 8;
                for (int stage : {8, 1}) {
                    auto g = makeGame();
                    if (stage != 8)
                        g->start(stage);
                    int previous = 0;
                    bool reverse = false;
                    for (int tick = 1; tick <= 40000 && !sequences[1].start; ++tick) {
                        g->step(input(tick));
                        const auto &pl = g->player();
                        const int now = pl.transitionTicks;
                        // A new sequence: the transition starts, changes direction or
                        // changes kind.
                        if (tick > 300 && now != 0 &&
                            (previous == 0 || (now > 0) != (previous > 0) ||
                             pl.reverseTransition != reverse)) {
                            auto &q = now > 0 ? sequences[0]
                                      : pl.reverseTransition ? sequences[1]
                                                             : sequences[2];
                            if (!q.start && (stage == 8 || &q == &sequences[1])) {
                                q.start = tick;
                                if (&q == &sequences[1])
                                    exitStage = stage;
                            }
                        }
                        previous = now;
                        reverse = pl.reverseTransition;
                        if (stage == 8 && tick >= 14000)
                            break;
                    }
                }
                for (const auto &q : sequences) {
                    if (!q.start) {
                        std::printf("[vr-bench] sequence %s: not reached in this session\n",
                                    q.name);
                        continue;
                    }
                    const int stage = &q == &sequences[1] ? exitStage : 8;
                    auto g = makeGame();
                    if (stage != 8)
                        g->start(stage);
                    for (int tick = 1; tick < q.start - 1; ++tick)
                        g->step(input(tick));
                    int frames = 0, outside = 0, worstOutside = 0, shots = 0;
                    float farthest = 0; // px past the old view's edge
                    std::vector<float> lifts;
                    // How much a piece's lift follows its sideways distance from the
                    // craft (per-frame correlation, averaged): near 1 is a V.
                    double corrSum = 0;
                    int corrFrames = 0;
                    std::string coreTrace;
                    for (int k = 0; k <= 1400; ++k) {
                        g->step(input(q.start - 1 + k));
                        if (g->player().transitionTicks == 0 && k > 1)
                            break;
                        if (k % 3)
                            continue;
                        g->renderNative(false, false);
                        const Canvas c = g->worldCanvas();
                        const float vx = float(g->player().worldX) / 65536.f,
                                    vy = float(g->player().worldY) / 65536.f,
                                    vw = float(g->canvas().width()),
                                    vh = float(g->canvas().height());
                        int out = 0, n = 0;
                        float coreX = 0, coreY = 0, coreLift = -1;
                        double sx = 0, sy = 0;
                        int pieces = 0;
                        for (const auto &d : c.draws())
                            if (!d.referenceOnly && d.vrLayer == VrLayer::Effect3 && d.sheet >= 0) {
                                if (d.spriteId == 111) {
                                    coreX = d.x + d.width * .5f;
                                    coreY = d.y + d.height * .5f;
                                    coreLift = d.vrLift;
                                } else {
                                    sx += d.x;
                                    sy += d.y;
                                    ++pieces;
                                }
                            }
                        if (coreLift < 0 && pieces) {
                            coreX = float(sx / pieces);
                            coreY = float(sy / pieces);
                        }
                        if (k % 30 == 0)
                            coreTrace += " " + (coreLift < 0 ? std::string("-")
                                                             : std::to_string(int(std::lround(
                                                                   100 * base.effectReach(3) *
                                                                   coreLift))));
                        {
                            double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
                            int m = 0;
                            for (const auto &d : c.draws())
                                if (!d.referenceOnly && d.vrLayer == VrLayer::Effect3 &&
                                    d.sheet >= 0 && d.spriteId != 111) {
                                    const double r = std::hypot(d.x - coreX, d.y - coreY),
                                                 l = d.vrLift;
                                    a += r, b += l, aa += r * r, bb += l * l, ab += r * l;
                                    ++m;
                                }
                            if (m >= 20) {
                                const double va = aa / m - (a / m) * (a / m),
                                             vb = bb / m - (b / m) * (b / m);
                                if (va > 1.e-9 && vb > 1.e-9) {
                                    corrSum += (ab / m - (a / m) * (b / m)) / std::sqrt(va * vb);
                                    ++corrFrames;
                                }
                            }
                        }
                        for (const auto &d : c.draws()) {
                            if (d.referenceOnly || d.vrLayer != VrLayer::Effect3 || d.sheet < 0)
                                continue;
                            ++n;
                            lifts.push_back(base.effectReach(3) * d.vrLift);
                            const float past = std::max(
                                std::max(vx - d.x, d.x + d.width - (vx + vw)),
                                std::max(vy - d.y, d.y + d.height - (vy + vh)));
                            if (past > 1) {
                                ++out;
                                farthest = std::max(farthest, past);
                            }
                        }
                        ++frames;
                        outside += out;
                        worstOutside = std::max(worstOutside, out);
                        // Pictures at a few points through the sequence.
                        if (n && (k % 60 == 0) && shots < 6) {
                            const std::string tag =
                                std::string("seq-") + q.name + "-k" + std::to_string(k);
                            bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                            bench.dump(tag + "-eye", false);
                            // From 1.2 m behind the seat, wide: the deck and the room
                            // around it.
                            bench.frame(c, false, {{0, seated.y, 1.2f}, 0, 0}, 1.2f, false,
                                        layout);
                            bench.dump(tag + "-wide", false);
                            // Effect sprites lie flat to the deck, so straight top and
                            // side views see them edge on. These look down at 45 degrees
                            // from above the seat, and across from the right at 53, so
                            // their depth shows as an offset.
                            bench.frame(c, false, {{0, 3.2f, .2f}, 0, -45}, .4f, false, layout);
                            bench.dump(tag + "-top", false);
                            bench.frame(c, false, {{2.f, seated.y, 0}, 53, 0}, .45f, false,
                                        layout);
                            bench.dump(tag + "-side", false);
                            ++shots;
                        }
                    }
                    std::sort(lifts.begin(), lifts.end());
                    const auto pick = [&](double v) {
                        return lifts.empty() ? 0.f : lifts[size_t(v * double(lifts.size() - 1))];
                    };
                    std::printf("[vr-bench] sequence %s (stage %d) from tick %d: %d frames, pieces past the "
                                "old view's edge %d in all (most %d in a frame), farthest %.0f px "
                                "past it; lift median %.3f, 90%% %.3f, max %.3f m\n",
                                q.name, stage, q.start, frames, outside, worstOutside, farthest, pick(.5),
                                pick(.9), pick(1));
                    std::printf("[vr-bench] sequence %s: lift against sideways distance, mean "
                                "per-frame correlation %.2f over %d frames; core lift every 30 "
                                "ticks (cm):%s\n",
                                q.name, corrFrames ? corrSum / corrFrames : 0., corrFrames,
                                coreTrace.c_str());
                }
            }

            // The tunnel crossing the playfield: follow every plane over
            // consecutive native ticks (5 ms apart) and measure how far it moves
            // per tick from the design eye, through the crossover.
            {
                bench.renderer.placement(base);
                const auto &frame = bench.renderer.frame();
                auto distanceAt = [&](float ratio) {
                    const Vec3 q = vr::deckPoint(base, frame, 240, 320, ratio, true);
                    const Vec3 v{q.x - frame.designEye.x, q.y - frame.designEye.y,
                                 q.z - frame.designEye.z};
                    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                };
                // Analytic: no jump and no change of speed where the grid crosses
                // the deck (BackgroundCrossRatio).
                const float x = vr::BackgroundCrossRatio;
                const float jump = std::abs(distanceAt(x + .0005f) - distanceAt(x - .0005f));
                const float behind = (distanceAt(x + .02f) - distanceAt(x)) / .02f,
                            ahead = (distanceAt(x) - distanceAt(x - .02f)) / .02f;
                const bool smooth = jump < .001f && std::abs(ahead / behind - 1) < .1f;
                std::printf("[vr-bench] tunnel mapping at the deck: jump %.5f m, speed %.3f m per "
                            "ratio behind, %.3f in front: %s\n",
                            jump, behind, ahead, smooth ? "ok" : "FAIL");
                failures += !smooth;
                double worstCross = 0, worstOther = 0;
                int crossings = 0;
                std::vector<float> previous;
                const int first = bestTick;
                auto g = gameAt(first);
                for (int tick = first; tick <= first + 300; ++tick) {
                    if (tick > first) {
                        g->step(input(tick));
                        g->renderNative(false, false);
                    }
                    auto grid = g->worldCanvas().decorativeGrid();
                    grid.nearestDepth = 512. * double(vr::ForwardEndRatio);
                    std::vector<float> ratios;
                    for (const auto &plane : projectGrid(grid))
                        ratios.push_back(float(grid.projection / plane.spacing / 512.));
                    for (float r : ratios) {
                        // The same plane one tick earlier is the nearest ratio above.
                        float match = 1.e9f;
                        for (float q : previous)
                            if (q >= r && q < match)
                                match = q;
                        if (match > 1.e8f || match - r > .2f)
                            continue;
                        const double step = std::abs(distanceAt(r) - distanceAt(match));
                        if (match >= x && r < x) {
                            worstCross = std::max(worstCross, step);
                            ++crossings;
                        } else if (r > x - .5f && r < x + 1)
                            worstOther = std::max(worstOther, step);
                    }
                    previous = ratios;
                    if (tick == first || tick == first + 2 || tick == first + 4) {
                        const Canvas c = g->worldCanvas();
                        bench.frame(c, false, {{2.2f, 1.2f, -1.f}, 90, 0}, .6f, false, layout);
                        bench.dump("cross-side-t" + std::to_string(tick - first), false);
                        bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                        bench.dump("cross-eye-t" + std::to_string(tick - first), false);
                    }
                }
                const bool ok = crossings > 0 && worstCross <= 1.25 * worstOther + 1.e-4;
                std::printf("[vr-bench] tunnel planes over 300 native ticks: %d crossings of the "
                            "deck, largest step %.4f m crossing vs %.4f m elsewhere near it: %s\n",
                            crossings, worstCross, worstOther, ok ? "ok" : "FAIL");
                failures += !ok;
            }

            // Splash: the frontend's warp field as a centred panel on the deck.
            {
                Frontend frontend(assets, out / "bench-profile.dat");
                for (int i = 0; i < 40; ++i)
                    frontend.step({});
                const Canvas stars = frontend.canvas();
                const auto panel = vr::panelLayout(480, 640, stars.width(), stars.height());
                bench.renderer.placement(base);
                bench.frame(stars, false, {seated, 0, 0}, 1.f, false, panel);
                std::cout << "[vr-bench] splash panel x" << panel.scale << ": starfield "
                          << (stars.starField().valid ? "valid" : "missing") << ", background "
                          << bench.renderer.stats().nearestBackground << ".."
                          << bench.renderer.stats().farthestBackground << " m, in front "
                          << bench.renderer.stats().forwardBeams << " beams to "
                          << bench.renderer.stats().nearestForward << " m\n";
                bench.dump("splash-panel");
                bench.frame(stars, false, {{6.f, 1.2f, -3.f}, 90, 0}, 1.f, false, panel);
                bench.dump("side-splash", false);
            }

            // The menu pointer: beam from the right hand, dot on the deck. Over a
            // frontend screen, then over a probe with a lifted effect covering
            // the dot and the beam's last stretch, against the same probe without it.
            {
                const Vec3 hand{.22f, 1.0f, -.25f};
                auto aimAt = [&](const Vec3 &target) {
                    Vec3 d{target.x - hand.x, target.y - hand.y, target.z - hand.z};
                    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                    vr::PointerState ps;
                    ps.visible = true;
                    ps.aim = {{hand.x, hand.y, hand.z}, {d.x / len, d.y / len, d.z / len}};
                    return ps;
                };
                bench.renderer.placement(base);
                Frontend frontend(assets, out / "bench-profile-pointer.dat");
                for (int i = 0; i < 400; ++i)
                    frontend.step({});
                const Canvas menu = frontend.canvas();
                const auto panel = vr::panelLayout(480, 640, menu.width(), menu.height());
                bench.frame(menu, false, {seated, 0, 0}, 1.f, false, panel); // sets the frame
                bench.renderer.pointer(
                    aimAt(vr::deckPoint(base, bench.renderer.frame(), 240, 330, 0, false)));
                bench.frame(menu, false, {seated, 0, 0}, 1.f, false, panel);
                std::cout << "[vr-bench] pointer over the frontend: shown "
                          << bench.renderer.stats().pointerShown << ", on the deck "
                          << bench.renderer.stats().pointerOnDeck << "\n";
                bench.dump("pointer-menu");

                // Probe: a dark lifted block (top effect layer) over the aim point.
                auto probe = [&](bool covered) {
                    Canvas c;
                    c.fill({0, 0, 1, 1}, 0);
                    if (covered) {
                        const auto first = c.draws().size();
                        c.alphaFill({100, 140, 40, 40}, 0x0008, 1.f);
                        c.vrLayerSince(first, VrLayer::Effect3);
                        c.vrLiftSince(first, .12f / base.effectReach(3));
                    }
                    return c;
                };
                const Canvas open = probe(false), blocked = probe(true);
                bench.frame(open, false, {seated, 0, 0});
                const Vec3 target = vr::deckPoint(base, bench.renderer.frame(), 120, 160, 0, false);
                const auto ps = aimAt(target);
                bench.renderer.pointer(ps);
                auto sample = [&](const std::vector<uint8_t> &rgb, const Vec3 &p) {
                    const auto lv = eyeView({seated, 0, 0}, -Ipd / 2, 1, EyeSize, 0);
                    const auto q = project(lv, p);
                    double g = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            g += rgb[(size_t(int(q[1]) + dy) * EyeSize + size_t(int(q[0]) + dx)) * 3 +
                                     1];
                    return g / 9;
                };
                const Vec3 dir{ps.aim.direction[0], ps.aim.direction[1], ps.aim.direction[2]};
                const float t = (target.z - hand.z) / dir.z; // deck is upright at pitch 0
                const Vec3 dot{target.x, target.y, target.z + .01f},
                    beam{hand.x + dir.x * (t - .06f), hand.y + dir.y * (t - .06f),
                         hand.z + dir.z * (t - .06f)};
                bench.frame(open, false, {seated, 0, 0});
                const auto clear = bench.left.read();
                bench.dump("pointer-open");
                bench.renderer.pointer(ps);
                bench.frame(blocked, false, {seated, 0, 0});
                const auto under = bench.left.read();
                bench.dump("pointer-behind-effect");
                const double dotRatio = sample(under, dot) / std::max(1., sample(clear, dot)),
                             beamRatio = sample(under, beam) / std::max(1., sample(clear, beam));
                const bool ok = std::abs(dotRatio - .5) < .08 && std::abs(beamRatio - .25) < .08 &&
                                sample(clear, dot) > 60;
                std::printf("[vr-bench] pointer behind a lifted effect (12 cm): dot %.0f -> %.0f "
                            "(x%.2f, want 0.5), beam 6 cm short of the deck %.0f -> %.0f (x%.2f, "
                            "want 0.25): %s\n",
                            sample(clear, dot), sample(under, dot), dotRatio, sample(clear, beam),
                            sample(under, beam), beamRatio, ok ? "ok" : "FAIL");
                failures += !ok;
                // The same dot seen in a pause menu on the HUD plane, over the world.
                auto hudLayout = layout;
                hudLayout.pointerOnHud = true;
                Canvas paused = world;
                {
                    PauseMenu menu;
                    Canvas overlay;
                    menu.draw(overlay);
                    const auto first = paused.draws().size();
                    paused.centeredUi(overlay);
                    paused.vrLayerSince(first, VrLayer::Screen);
                }
                bench.frame(paused, false, {seated, 0, 0}, 1.f, false, hudLayout);
                bench.renderer.pointer(
                    aimAt(vr::deckPoint(base, bench.renderer.frame(), 240, 300, 0, false, true)));
                bench.frame(paused, false, {seated, 0, 0}, 1.f, false, hudLayout);
                bench.dump("pointer-pause");
                bench.renderer.pointer({});
            }

            // Original: the raster of the panning view as a panel at pitch 45.
            {
                game->renderNative(true, true);
                const Canvas original = game->canvas();
                auto p = base;
                p.deckPitch = 45;
                bench.renderer.placement(p);
                bench.frame(original, true, {seated, 0, -22.5f}, 1.f, false,
                            vr::panelLayout(480, 640, original.width(), original.height()));
                bench.dump("original-p45");
            }

            // Disparity measured from rendered pixels, seen from the design eye:
            // dots on the deck, at the farthest grid depth, on the top effect
            // layer and in front of the deck (a glyph at ratio 0.6).
            {
                bench.renderer.placement(base);
                Canvas probe;
                probe.beam(120.5f, 60.5f, 120.5f, 60.5f, 0xffff, 2.f, 2.f);
                probe.beam(120.5f, 260.5f, 120.5f, 260.5f, 0xffff, 2.f, 2.f);
                probe.depthSince(1, 12.f);
                probe.beam(60.5f, 160.5f, 60.5f, 160.5f, 0xffff, 2.f, 2.f);
                probe.vrLayerSince(2, VrLayer::Effect3);
                probe.vrLiftSince(2, 1.f);
                probe.beam(180.5f, 160.5f, 180.5f, 160.5f, 0xffff, 2.f, 2.f);
                probe.depthSince(3, .6f);
                bench.frame(probe, false, {seated, 0, 0});
                const auto l = bench.left.read(), r = bench.right.read();
                bench.dump("disparity-probe");
                const auto &frame = bench.renderer.frame();
                const Vec3 points[4]{vr::deckPoint(base, frame, 120.5f, 60.5f, 0, false),
                                     vr::deckPoint(base, frame, 120.5f, 260.5f, 12.f, false),
                                     vr::deckPoint(base, frame, 60.5f, 160.5f, 0, false, false,
                                                   base.effectReach(3)),
                                     vr::deckPoint(base, frame, 180.5f, 160.5f, .6f, false)};
                const char *names[4]{"deck", "far grid depth", "nearest effect particle",
                                     "in front (ratio 0.6)"};
                const Pose pose{seated, 0, 0};
                const auto lv = eyeView(pose, -Ipd / 2, 1, EyeSize, 0),
                           rv = eyeView(pose, Ipd / 2, 1, EyeSize, 0);
                const double focal = EyeSize / 2.;
                double deck = 0;
                for (int which = 0; which < 4; ++which) {
                    const Vec3 point = points[which];
                    const auto pl = project(lv, point), pr = project(rv, point);
                    const auto ml = centroid(l, int(pl[0]) - 40, int(pl[1]) - 40, int(pl[0]) + 40,
                                             int(pl[1]) + 40),
                               mr = centroid(r, int(pr[0]) - 40, int(pr[1]) - 40, int(pr[0]) + 40,
                                             int(pr[1]) + 40);
                    const double depth = seated.z - point.z; // along the view axis
                    const double expected = focal * Ipd / depth, measured = ml[0] - mr[0];
                    if (which == 0)
                        deck = measured;
                    bool ok = ml[2] > 0 && mr[2] > 0 && std::abs(measured - expected) < .5 &&
                              std::abs(ml[1] - mr[1]) < .5;
                    // Nearer than the deck must read crossed: more disparity than the deck.
                    if (which >= 2)
                        ok = ok && measured - deck > 0;
                    std::printf("[vr-bench] disparity %s at %.3f m: measured %.2f px, expected "
                                "%.2f px (64 mm IPD, %.0f px focal), %+.2f px against the deck "
                                "(%s), vertical %.2f px: %s\n",
                                names[which], depth, measured, expected, focal, measured - deck,
                                which == 0 ? "reference" : measured > deck ? "crossed" : "uncrossed",
                                ml[1] - mr[1], ok ? "ok" : "FAIL");
                    failures += !ok;
                }
            }

            // playfieldPoint on the whole world at every pitch: a ray from the
            // seated head through a known world point returns that point.
            for (float pitch : {0.f, 30.f, 45.f, 60.f}) {
                auto p = base;
                p.deckPitch = pitch;
                bench.renderer.placement(p);
                bench.frame(world, false, {seated, 0, 0}, 1.f, false, layout);
                const auto &frame = bench.renderer.frame();
                double worst = 0;
                for (float x : {10.f, 240.f, 470.f})
                    for (float y : {10.f, 320.f, 630.f}) {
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
                std::printf("[vr-bench] playfieldPoint world 480x640 pitch %.0f: worst error %.5f "
                            "logical px, backward ray missed: %s\n",
                            pitch, worst, ok ? "ok" : "FAIL");
                failures += !ok;
            }

            // The host's mapping: a pointed world point W is the game's pointer
            // W / 2. Hold each target and check where the craft really ends up.
            {
                double worst = 0;
                for (auto [wx, wy] : {std::pair<int, int>{40, 60}, {240, 320}, {440, 600},
                                      {100, 500}, {400, 100}}) {
                    auto g = std::make_unique<Game>(assets);
                    g->setNativeRate(true, 6);
                    g->start(0);
                    for (int tick = 0; tick < 300; ++tick)
                        g->step({wx / 2, wy / 2, 0, 0});
                    const auto &ship = g->entities().at(EntityPool::Player);
                    const double sx = (ship.x + g->player().worldX) / 65536.,
                                 sy = (ship.y + g->player().worldY) / 65536.;
                    worst = std::max(worst, std::hypot(sx - wx, sy - wy));
                    std::printf("[vr-bench] pointed at world (%d, %d): craft at (%.1f, %.1f)\n", wx,
                                wy, sx, sy);
                }
                const bool ok = worst < 2.5;
                std::printf("[vr-bench] pointer to craft across the world: worst %.2f px: %s\n",
                            worst, ok ? "ok" : "FAIL");
                failures += !ok;
            }

            // The craft's trail, its converging sequences (warp-in, power-up
            // collection), shatter fragments, the play pointer and the sound
            // pulse. One long stage 8 session finds the moments; each is then
            // replayed and followed. Lifts are read back from the draws and the
            // placement, so they're the ones the renderer used.
            {
                roundActive = true;
                bench.renderer.placement(base);
                // This session chases the falling power-ups (sheep pickups), so
                // the craft collects some and grows a trail. Deterministic, so
                // replaying it to a tick gives the same game.
                auto seek = [&](const Game &g, int tick) {
                    auto in = input(tick);
                    const auto &pl = g.player();
                    int best = -1;
                    for (size_t i = EntityPool::PickupFirst;
                         i < EntityPool::PickupFirst + EntityPool::PickupCount; ++i) {
                        const auto &e = g.entities().at(i);
                        if ((e.behavior & 255) == 15 && (best < 0 || e.y > g.entities().at(size_t(best)).y))
                            best = int(i);
                    }
                    if (best >= 0) {
                        const auto &e = g.entities().at(size_t(best));
                        // The craft sits at camera + x with the camera at x, so a
                        // world point W is the pointer W / 2 (as the host maps it).
                        in.x = std::clamp(e.x / 131072, 4, 236);
                        in.y = std::clamp(e.y / 131072 + 6, 40, 316);
                        (void)pl;
                    }
                    return in;
                };
                auto stepSeek = [&](Game &g, int tick) { g.step(seek(g, tick)); };
                auto seekAt = [&](int ticks) {
                    auto g = makeGame();
                    for (int tick = 1; tick <= ticks; ++tick)
                        stepSeek(*g, tick);
                    g->renderNative(false, false);
                    return g;
                };
                std::FILE *roundLog = std::fopen((out / "round-trails.txt").string().c_str(), "w");
                auto both = [&](const char *format, auto... args) {
                    std::printf(format, args...);
                    if (roundLog)
                        std::fprintf(roundLog, format, args...);
                };
                long pickupTicks = 0;
                int trailTick = 0, bestPower = 0, warpStart = 0, collectStart = 0,
                    shatterStart = 0, deathStart = 0;
                {
                    auto g = makeGame();
                    int previous = 0;
                    for (int tick = 1; tick <= 14000; ++tick) {
                        stepSeek(*g, tick);
                        for (size_t i = EntityPool::PickupFirst;
                             i < EntityPool::PickupFirst + EntityPool::PickupCount; ++i)
                            pickupTicks += (g->entities().at(i).behavior & 255) == 15;
                        const auto &pl = g->player();
                        const int now = pl.transitionTicks;
                        const bool collecting =
                            (g->entities().at(EntityPool::Player).flags & 128u) != 0;
                        if (tick > 300) {
                            if (now == 0 && g->phase() == GamePhase::Playing &&
                                pl.sheepPower > bestPower) {
                                bestPower = pl.sheepPower;
                                trailTick = tick + 60; // let the trail stretch out
                            }
                            if (now < 0 && previous >= 0 && !pl.reverseTransition) {
                                if (collecting && !collectStart)
                                    collectStart = tick;
                                if (!collecting && !warpStart)
                                    warpStart = tick;
                            }
                            if (now > 0 && previous <= 0 && !deathStart)
                                deathStart = tick;
                            if (!shatterStart)
                                for (size_t i = 0; i < EntityPool::Player; ++i) {
                                    const auto &e = g->entities().at(i);
                                    if (e.behavior && e.drawing == 1 && e.scale == 0) {
                                        shatterStart = tick;
                                        break;
                                    }
                                }
                        }
                        previous = now;
                    }
                }
                both("[vr-bench] round: trail moment tick %d (sheep power %d), warp-in from %d, "
                     "power-up from %d, shatter from %d, death from %d; power-ups on the "
                     "field for %ld pickup-ticks\n",
                     trailTick, bestPower, warpStart, collectStart, shatterStart, deathStart,
                     pickupTicks);

                // Lift statistics for one class of draw over a canvas, in metres.
                struct Lifts {
                    std::vector<float> v;
                    void add(float m) { v.push_back(m); }
                    float at(double q) {
                        if (v.empty())
                            return 0;
                        std::sort(v.begin(), v.end());
                        return v[size_t(q * double(v.size() - 1))];
                    }
                };
                auto craftCentre = [](const Canvas &c, float &x, float &y) {
                    double sx = 0, sy = 0, n = 0;
                    for (const auto &d : c.draws())
                        if (!d.referenceOnly && d.sheet >= 0 &&
                            (d.vrLayer == VrLayer::Effect3 || d.spriteId >= 358)) {
                            sx += d.x + d.width * .5;
                            sy += d.y + d.height * .5;
                            ++n;
                        }
                    x = float(sx / std::max(n, 1.)), y = float(sy / std::max(n, 1.));
                    return n > 0;
                };
                // Pictures around a point on the deck: eye pair from the seat, a
                // close view across from the right at 53 degrees and one looking
                // down at 45 from above the seat.
                auto views = [&](const Canvas &c, const std::string &tag, float cx, float cy) {
                    bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                    bench.dump(tag + "-eye");
                    const Vec3 at = vr::deckPoint(base, bench.renderer.frame(), cx, cy, 0, false);
                    bench.frame(c, false, {{at.x + 1.1f, at.y, -1.05f}, 90, 0}, .55f, false, layout);
                    bench.dump(tag + "-side", false);
                    bench.frame(c, false, {{at.x + .9f, at.y + .1f, at.z + .9f}, 45, -5}, .4f,
                                false, layout);
                    bench.dump(tag + "-oblique", false);
                };

                // The trail: followers behind the craft, before (flat, trail
                // reach 0) and after, over 30 ticks.
                if (trailTick && bestPower >= 2) {
                    auto g = seekAt(trailTick);
                    float worstStep = 0, nearest = 1.e9f;
                    std::vector<float> previousLifts;
                    for (int k = 0; k <= 30; ++k) {
                        if (k) {
                            stepSeek(*g, trailTick + k);
                            g->renderNative(false, false);
                        }
                        const Canvas c = g->worldCanvas();
                        float cx = 0, cy = 0;
                        craftCentre(c, cx, cy);
                        std::vector<float> lifts; // per silhouette, by age
                        for (const auto &d : c.draws())
                            if (!d.referenceOnly && d.silhouette && d.sheet >= 0)
#ifdef GRPP_VR_TRAIL_LAYER
                                lifts.push_back(d.vrLayer == VrLayer::Trail
                                                    ? base.effectReach(4) * d.vrLift
                                                    : 0.f);
#else
                                lifts.push_back(0.f);
#endif
                        if (lifts.size() == previousLifts.size())
                            for (size_t i = 0; i < lifts.size(); ++i)
                                worstStep = std::max(worstStep,
                                                     std::abs(lifts[i] - previousLifts[i]));
                        previousLifts = lifts;
                        bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                        if (bench.renderer.stats().nearestEffect > 0)
                            nearest = std::min(nearest, bench.renderer.stats().nearestEffect);
                        if (k == 0 || k == 30) {
                            std::string list;
                            for (float l : lifts)
                                list += " " + std::to_string(int(std::lround(l * 100)));
                            both("[vr-bench] trail tick %d+%d: %zu followers, depth behind the "
                                 "deck oldest to newest (cm):%s; renderer's deepest %.3f m\n",
                                 trailTick, k, lifts.size(), list.c_str(),
                                 bench.renderer.stats().deepestTrail);
                            const std::string tag = "trail-t" + std::to_string(k);
                            views(c, tag, cx, cy);
#ifdef GRPP_VR_TRAIL_LAYER
                            if (k == 0) {
                                auto flat = base;
                                flat.trailDepth = 0;
                                bench.renderer.placement(flat);
                                views(c, "trail-flat", cx, cy);
                                bench.renderer.placement(base);
                            }
#endif
                        }
                    }
                    both("[vr-bench] trail over 30 ticks: largest frame-to-frame change of a "
                         "follower's depth %.4f m, nearest lifted content %.3f m from the design "
                         "eye (near fade %.2f)\n",
                         worstStep, nearest > 1.e8f ? 0.f : nearest, base.nearFade);
                    failures += nearest < 1.e8f && nearest < base.nearFade + .1f - 1.e-4f;
                } else
                    both("[vr-bench] trail: no follower in this session\n");

                // Converging sequences and the shatter, followed every 3 ticks.
                struct Follow {
                    const char *name;
                    int start;
                    VrLayer layer;
                };
                const Follow follows[]{{"warp-in", warpStart, VrLayer::Effect3},
                                       {"power-up", collectStart, VrLayer::Effect3},
                                       {"shatter", shatterStart, VrLayer::Effect2}};
                for (const auto &q : follows) {
                    if (!q.start) {
                        both("[vr-bench] %s: not reached in this session\n", q.name);
                        continue;
                    }
                    const int effectClass = int(q.layer) - int(VrLayer::Effect1) + 1;
                    auto g = seekAt(q.start - 1);
                    Lifts all;
                    std::string coreTrace, medianTrace;
                    double corrSum = 0;
                    int corrFrames = 0, shots = 0;
                    float nearest = 1.e9f;
                    const int length = q.name[0] == 'w' ? 300 : q.name[0] == 'p' ? 120 : 192;
                    for (int k = 0; k <= length; k += 3) {
                        for (int j = 0; j < 3 && k; ++j)
                            stepSeek(*g, q.start - 1 + k - 2 + j);
                        g->renderNative(false, false);
                        const Canvas c = g->worldCanvas();
                        Lifts frame;
                        float coreLift = -1;
                        float cx = 0, cy = 0;
                        craftCentre(c, cx, cy);
                        double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
                        int m = 0;
                        for (const auto &d : c.draws()) {
                            if (d.referenceOnly || d.vrLayer != q.layer || d.sheet < 0)
                                continue;
                            const float l = base.effectReach(effectClass) * d.vrLift;
                            if (d.spriteId == 111) {
                                coreLift = l;
                                continue;
                            }
                            frame.add(l);
                            all.add(l);
                            const double r = std::hypot(d.x - cx, d.y - cy);
                            a += r, b += l, aa += r * r, bb += double(l) * l, ab += r * l;
                            ++m;
                        }
                        if (m >= 20) {
                            const double va = aa / m - (a / m) * (a / m),
                                         vb = bb / m - (b / m) * (b / m);
                            if (va > 1.e-9 && vb > 1.e-9) {
                                corrSum += (ab / m - (a / m) * (b / m)) / std::sqrt(va * vb);
                                ++corrFrames;
                            }
                        }
                        if (k % 12 == 0) {
                            coreTrace += " " + (coreLift < 0 ? std::string("-")
                                                             : std::to_string(int(
                                                                   std::lround(coreLift * 100))));
                            medianTrace +=
                                " " + (frame.v.empty() ? std::string("-")
                                                       : std::to_string(int(std::lround(
                                                             frame.at(.5) * 100))));
                        }
                        if (!frame.v.empty()) {
                            bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                            if (bench.renderer.stats().nearestEffect > 0)
                                nearest = std::min(nearest, bench.renderer.stats().nearestEffect);
                        }
                        const int every = length / 4 / 3 * 3;
                        if (!frame.v.empty() && k % every == 0 && shots < 5) {
                            views(c, std::string("round-") + q.name + "-k" + std::to_string(k), cx,
                                  cy);
                            ++shots;
                        }
                    }
                    const size_t n = all.v.size();
                    both("[vr-bench] %s from tick %d: %zu pieces over the sequence, lift median "
                         "%.3f, 90%% %.3f, max %.3f m; lift against sideways distance %.2f (mean "
                         "per-frame correlation over %d frames); nearest %.3f m from the design "
                         "eye\n",
                         q.name, q.start, n, all.at(.5), all.at(.9), all.at(1),
                         corrFrames ? corrSum / corrFrames : 0., corrFrames,
                         nearest > 1.e8f ? 0.f : nearest);
                    both("[vr-bench] %s every 12 ticks, piece median (cm):%s; core (cm):%s\n",
                         q.name, medianTrace.c_str(), coreTrace.c_str());
                    failures += nearest < 1.e8f && nearest < base.nearFade + .1f - 1.e-4f;
                }

                // The craft's glow on the deck through the warp-in's landing, a
                // tick a display frame: its strength over the landing, the
                // largest change in one frame, and views as it comes down.
                if (warpStart) {
                    auto g = seekAt(warpStart - 1);
                    float lastGlow = -1, worstGlow = 0, topGlow = 0;
                    std::string curve;
                    int shot = 0;
                    for (int k = 0; k <= 330; ++k) {
                        if (k) {
                            stepSeek(*g, warpStart - 1 + k);
                            g->renderNative(false, false);
                        }
                        const Canvas c = g->worldCanvas();
                        bench.renderer.source(c, false, 0, layout);
                        bench.renderer.prepareFrame(k / 60.0);
                        const auto &s = bench.renderer.stats();
                        if (lastGlow >= 0)
                            worstGlow = std::max(worstGlow, std::abs(s.glowStrength - lastGlow));
                        lastGlow = s.glowStrength;
                        topGlow = std::max(topGlow, s.glowStrength);
                        if (k % 6 == 0) {
                            char item[64];
                            std::snprintf(item, sizeof item, " %d:%.1f/%.3f/%.1f", k,
                                          s.craftX >= 0 ? s.craftLift * 100 : -1.f, s.glowStrength,
                                          s.glowRadius * 1000);
                            curve += item;
                        }
                        // Coming down through 10 cm and 3 cm.
                        const bool take = s.craftX >= 0 && s.craftLift > 0 && k > 20 &&
                                          ((shot == 0 && s.craftLift < .10f) ||
                                           (shot == 1 && s.craftLift < .03f));
                        if (take && !skipRender()) {
                            const std::string name =
                                std::string("warpin-glow-") + (shot ? "3cm" : "10cm");
                            for (int eye = 0; eye < 2; ++eye)
                                bench.renderer.renderEye(
                                    eye, eyeView({seated, 0, 0}, (eye ? .5f : -.5f) * Ipd, 1.f,
                                                 EyeSize,
                                                 eye ? bench.right.framebuffer : bench.left.framebuffer));
                            bench.dump(name);
                            const Vec3 at = vr::deckPoint(base, bench.renderer.frame(), s.craftX,
                                                          s.craftY, 0, false);
                            for (int eye = 0; eye < 2; ++eye)
                                bench.renderer.renderEye(
                                    eye, eyeView({{at.x + .45f, at.y + .25f, at.z + .45f}, 45, -25},
                                                 (eye ? .5f : -.5f) * Ipd, .3f, EyeSize,
                                                 eye ? bench.right.framebuffer : bench.left.framebuffer));
                            bench.dump(name + "-oblique", false);
                            both("[vr-bench] warp-in glow: %s at frame %d, lift %.2f cm, glow %.3f, "
                                 "radius %.1f mm, colour %.2f %.2f %.2f\n",
                                 name.c_str(), k, s.craftLift * 100, s.glowStrength,
                                 s.glowRadius * 1000, s.glowColour[0], s.glowColour[1],
                                 s.glowColour[2]);
                        }
                        shot += take;
                    }
                    both("[vr-bench] warp-in glow from tick %d: up to %.3f, largest change in one "
                         "frame %.4f; every 6 frames frame:lift cm (-1 no craft)/glow/radius mm:%s\n",
                         warpStart, topGlow, worstGlow, curve.c_str());
                    failures += worstGlow > .02f;
                }

#ifdef GRPP_VR_TRAIL_LAYER
                // The play pointer: from the right hand to the craft at the busy
                // moment, its colour over 6 s and its fade near the craft, and the
                // same beam behind a lifted block (depth test).
                {
                    const Vec3 hand{.22f, 1.0f, -.25f};
                    vr::PointerState ps;
                    ps.visible = true;
                    ps.toCraft = true;
                    ps.pulse = 1;
                    float cx = 0, cy = 0;
                    craftCentre(world, cx, cy);
                    bench.frame(world, false, {seated, 0, 0}, 1.f, false, layout);
                    const Vec3 craft = vr::deckPoint(base, bench.renderer.frame(),
                                                     bench.renderer.stats().craftX,
                                                     bench.renderer.stats().craftY, 0, false);
                    Vec3 d{craft.x - hand.x, craft.y - hand.y, craft.z - hand.z};
                    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                    ps.aim = {{hand.x, hand.y, hand.z}, {d.x / len, d.y / len, d.z / len}};
                    bench.renderer.pointer(ps);
                    for (double t : {0., 1., 2., 3., 4., 5.}) {
                        bench.renderer.source(world, false, 0, layout);
                        bench.renderer.prepareFrame(t);
                        for (int eye = 0; eye < 2; ++eye)
                            bench.renderer.renderEye(
                                eye, eyeView({seated, 0, 0}, (eye ? .5f : -.5f) * Ipd, 1.f, EyeSize,
                                             eye ? bench.right.framebuffer
                                                 : bench.left.framebuffer));
                        const auto &s = bench.renderer.stats();
                        both("[vr-bench] play pointer t=%.0f s: shown %d to craft %d at deck "
                             "(%.0f, %.0f), colour %.2f %.2f %.2f, light %.2f\n",
                             t, int(s.pointerShown), int(s.pointerToCraft), s.craftX, s.craftY,
                             s.pointerColour[0], s.pointerColour[1], s.pointerColour[2],
                             s.pointerLight);
                        if (t == 0 || t == 2 || t == 4)
                            bench.dump("play-pointer-t" + std::to_string(int(t)));
                    }
                    // Brightness along the beam near the craft, left eye: sample the
                    // beam's projected centre line at fractions of its length.
                    {
                        bench.renderer.source(world, false, 0, layout);
                        bench.renderer.prepareFrame(0);
                        const auto lv = eyeView({seated, 0, 0}, -Ipd / 2, 1, EyeSize,
                                                bench.left.framebuffer);
                        bench.renderer.renderEye(0, lv);
                        const auto rgb = bench.left.read();
                        auto pointerOff = ps;
                        pointerOff.visible = false;
                        bench.renderer.pointer(pointerOff);
                        bench.renderer.source(world, false, 0, layout);
                        bench.renderer.prepareFrame(0);
                        bench.renderer.renderEye(0, lv);
                        const auto plain = bench.left.read();
                        bench.renderer.pointer(ps);
                        std::string along;
                        for (float f : {.3f, .5f, .7f, .8f, .9f, .95f, .99f}) {
                            const Vec3 p{hand.x + d.x * f, hand.y + d.y * f, hand.z + d.z * f};
                            const auto q = project(lv, p);
                            double best = 0;
                            for (int dy = -3; dy <= 3; ++dy)
                                for (int dx = -3; dx <= 3; ++dx) {
                                    const size_t i =
                                        (size_t(int(q[1]) + dy) * EyeSize + size_t(int(q[0]) + dx)) *
                                        3;
                                    double v = 0;
                                    for (int ch = 0; ch < 3; ++ch)
                                        v += std::max(0, int(rgb[i + ch]) - int(plain[i + ch]));
                                    best = std::max(best, v);
                                }
                            char item[48];
                            std::snprintf(item, sizeof item, " %.0f%%:%.0f", f * 100, best);
                            along += item;
                        }
                        both("[vr-bench] play pointer light added along the beam (fraction of "
                             "the way to the craft: summed RGB, brightest pixel near the line):"
                             "%s\n",
                             along.c_str());
                    }
                    // Depth test: a dark block lifted 45 cm, sitting on the beam where
                    // it passes 45 cm off the deck, so the beam's stretch between it
                    // and the craft runs behind it.
                    {
                        Canvas c = world;
                        const auto first = c.draws().size();
                        const float s = 1.f - .45f / std::max(1.e-3f, std::abs(d.z));
                        const Vec3 p{hand.x + d.x * s, hand.y + d.y * s, hand.z + d.z * s};
                        const auto &f = bench.renderer.frame();
                        const Vec3 local{p.x - f.centre.x, p.y - f.centre.y, p.z - f.centre.z};
                        const float bx = (local.x / f.width + .5f) * f.logicalWidth,
                                    by = (.5f - local.y / f.height) * f.logicalHeight;
                        c.alphaFill({int(bx) - 15, int(by) - 15, 30, 30}, 0x0008, 1.f);
                        c.vrLayerSince(first, VrLayer::Effect3);
                        c.vrLiftSince(first, .45f / base.effectReach(3));
                        bench.frame(c, false, {seated, 0, 0}, 1.f, false, layout);
                        bench.dump("play-pointer-behind-effect");
                        both("[vr-bench] play pointer behind a 45 cm lifted block at deck (%.0f, "
                             "%.0f): see play-pointer-behind-effect\n",
                             bx, by);
                    }
                    bench.renderer.pointer({});
                }

                // The play pointer through a stage clear: the craft's exit (the
                // core rises to the reach) and on past its end with no craft. One
                // prepared frame a game update at 60 Hz, so the 0.2 s fades run
                // as on the headset; eye pairs at a few moments. It must show on
                // every frame, and its end must follow the core while it's there.
                {
                    int exitAt = 0;
                    {
                        auto g = makeGame();
                        g->start(1);
                        for (int tick = 1; tick <= 40000 && !exitAt; ++tick) {
                            g->step(input(tick));
                            if (tick > 300 && g->player().transitionTicks < 0 &&
                                g->player().reverseTransition)
                                exitAt = tick;
                        }
                    }
                    if (!exitAt)
                        both("[vr-bench] stage clear pointer: no stage clear in this session\n");
                    else {
                        auto g = makeGame();
                        g->start(1);
                        for (int tick = 1; tick < exitAt - 10; ++tick)
                            g->step(input(tick));
                        const Vec3 hand{.22f, 1.0f, -.25f};
                        vr::PointerState ps;
                        ps.visible = true;
                        ps.toCraft = true;
                        ps.pulse = .5f;
                        int hidden = 0, frames = 0, ended = 0, shots = 0, shotRise = 0;
                        float worstFollow = 0, topLift = 0, lastLift = -1, worstStep = 0,
                              topGlow = 0, lastGlow = -1, worstGlow = 0;
                        // The rise: never down, slow at first and faster as it goes.
                        // Lift at a quarter and half of the exit, and the largest step
                        // in each half.
                        const float rise = std::min(base.craftRise, base.effectReach(3));
                        float worstDrop = 0, liftQuarter = -1, liftHalf = -1, stepEarly = 0,
                              stepLate = 0;
                        std::string trace, curve;
                        // A shot or pickup from just before the exit, pasted over the
                        // glow at the top of the hover.
                        bool haveStandIn = false;
                        Draw standIn{};
                        for (int k = 0; k < 1400 && !(ended && k > ended + 90); ++k) {
                            const int tick = exitAt - 10 + k;
                            g->step(input(tick));
                            g->renderNative(false, false);
                            const Canvas c = g->worldCanvas();
                            const auto wl = vr::worldLayout(g->player().worldWidth(),
                                                            g->player().worldHeight(),
                                                            g->canvas().height());
                            // Aim at the deck a little left of centre, as a hand would
                            // rest once the craft's gone.
                            {
                                const auto f = vr::deckFrame(base, wl.worldWidth, wl.worldHeight);
                                const Vec3 at{f.centre.x - .1f, f.centre.y - .1f, f.centre.z};
                                Vec3 d{at.x - hand.x, at.y - hand.y, at.z - hand.z};
                                const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                                ps.aim = {{hand.x, hand.y, hand.z},
                                          {d.x / len, d.y / len, d.z / len}};
                            }
                            bench.renderer.pointer(ps);
                            bench.renderer.source(c, false, 0, wl);
                            bench.renderer.prepareFrame(k / 60.0);
                            const auto &s = bench.renderer.stats();
                            ++frames;
                            hidden += !s.pointerShown;
                            const bool craft = s.craftX >= 0;
                            // The glow's strength, smooth frame to frame, also as it
                            // fades out after the craft's gone.
                            if (lastGlow >= 0)
                                worstGlow = std::max(worstGlow, std::abs(s.glowStrength - lastGlow));
                            lastGlow = s.glowStrength;
                            if (!haveStandIn && craft && k <= 10)
                                for (const auto &d : c.draws())
                                    if (!d.referenceOnly && d.sheet >= 0 && !d.vrCraft &&
                                        d.vrLayer == VrLayer::Play && d.hudAnchor == HudAnchor::None &&
                                        d.spriteId != 111 && d.width >= 3 && d.width <= 24 &&
                                        std::abs(d.x + d.width * .5f - s.craftX) < 40 &&
                                        std::abs(d.y + d.height * .5f - s.craftY) < 60) {
                                        standIn = d;
                                        haveStandIn = true;
                                        break;
                                    }
                            const float exitShare =
                                g->player().reverseTransition
                                    ? std::min(float(-g->player().transitionTicks) / 100.f, 1.f)
                                    : 0.f;
                            if (craft && g->player().reverseTransition) {
                                // The core's rise: never down, no jump.
                                if (lastLift >= 0) {
                                    const float step = s.craftLift - lastLift;
                                    worstStep = std::max(worstStep, std::abs(step));
                                    worstDrop = std::min(worstDrop, step);
                                    (exitShare <= .5f ? stepEarly : stepLate) =
                                        std::max(exitShare <= .5f ? stepEarly : stepLate, step);
                                }
                                if (liftQuarter < 0 && exitShare >= .25f)
                                    liftQuarter = s.craftLift;
                                if (liftHalf < 0 && exitShare >= .5f)
                                    liftHalf = s.craftLift;
                                lastLift = s.craftLift;
                                topGlow = std::max(topGlow, s.glowStrength);
                            }
                            if ((craft && g->player().reverseTransition) ||
                                (ended && k <= ended + 30)) {
                                if (k % 6 == 0) {
                                    char item[64];
                                    std::snprintf(item, sizeof item, " %d:%.2f/%.3f/%.1f", k,
                                                  craft ? s.craftLift * 100 : 0.f, s.glowStrength,
                                                  s.glowRadius * 1000);
                                    curve += item;
                                }
                            }
                            if (craft) {
                                // The end on the deck under the craft, where its glow is,
                                // whatever the core's height.
                                const Vec3 want = vr::deckPoint(base, bench.renderer.frame(),
                                                                s.craftX, s.craftY, 0, false);
                                if (s.craftPresence >= 1) {
                                    const float dx = s.pointerEnd[0] - want.x,
                                                dy = s.pointerEnd[1] - want.y,
                                                dz = s.pointerEnd[2] - want.z;
                                    worstFollow = std::max(worstFollow,
                                                           std::sqrt(dx * dx + dy * dy + dz * dz));
                                }
                                topLift = std::max(topLift, s.craftLift);
                            }
                            if (!ended && k > 12 && !craft)
                                ended = k;
                            if (k % 24 == 0 || k == ended) {
                                char item[64];
                                // And how far off the deck the beam ends.
                                const auto &fr = bench.renderer.frame();
                                const float off = (s.pointerEnd[0] - fr.centre.x) * fr.normal.x +
                                                  (s.pointerEnd[1] - fr.centre.y) * fr.normal.y +
                                                  (s.pointerEnd[2] - fr.centre.z) * fr.normal.z;
                                std::snprintf(item, sizeof item, " %d:%s%.0f/%.2f/%.0f%s", k,
                                              craft ? "" : "-", craft ? s.craftLift * 100 : 0.f,
                                              s.craftPresence, off * 100,
                                              s.pointerShown ? "" : "!");
                                trace += item;
                            }
                            // Rising (25%, 60% and 90% of the exit), just after the
                            // craft's gone and settled there.
                            const bool riseShot =
                                craft && g->player().reverseTransition &&
                                ((shotRise == 0 && exitShare >= .25f) ||
                                 (shotRise == 1 && exitShare >= .6f) ||
                                 (shotRise == 2 && exitShare >= .9f));
                            shotRise += riseShot;
                            const bool shot =
                                riseShot || (ended && (k == ended + 3 || k == ended + 60));
                            auto eyes = [&](const std::string &name) {
                                for (int eye = 0; eye < 2; ++eye)
                                    bench.renderer.renderEye(
                                        eye, eyeView({seated, 0, 0}, (eye ? .5f : -.5f) * Ipd,
                                                     1.f, EyeSize,
                                                     eye ? bench.right.framebuffer
                                                         : bench.left.framebuffer));
                                bench.dump(name);
                            };
                            // From the right and above, so the gap between the core and
                            // its glow shows: aimed halfway between them, backing off as
                            // the core rises so both stay in view.
                            auto oblique = [&](const std::string &name) {
                                const float lift = craft ? s.craftLift : 0.f,
                                            back = 1.f + 2.f * lift;
                                const Vec3 at = vr::deckPoint(base, bench.renderer.frame(),
                                                              s.craftX, s.craftY, 0, false, false,
                                                              .5f * lift);
                                for (int eye = 0; eye < 2; ++eye)
                                    bench.renderer.renderEye(
                                        eye, eyeView({{at.x + .45f * back, at.y + .25f * back,
                                                       at.z + .45f * back},
                                                      45, -25},
                                                     (eye ? .5f : -.5f) * Ipd, .3f, EyeSize,
                                                     eye ? bench.right.framebuffer
                                                         : bench.left.framebuffer));
                                bench.dump(name + "-oblique", false);
                            };
                            if (shot && !skipRender()) {
                                const std::string name = "clear-pointer-k" + std::to_string(k);
                                eyes(name);
                                if (craft)
                                    oblique(name);
                                ++shots;
                                if (riseShot && shotRise == 1 && haveStandIn) {
                                    // A shot or pickup on the deck crossing the glow, a
                                    // quarter of the way up, while the glow is still strong.
                                    Canvas over = c;
                                    Draw d = standIn;
                                    d.x = s.craftX - d.width * .5f + 4;
                                    d.y = s.craftY - d.height * .5f + 6;
                                    over.appendDraw(d);
                                    bench.renderer.pointer(ps);
                                    bench.renderer.source(over, false, 0, wl);
                                    bench.renderer.prepareFrame(k / 60.0);
                                    eyes("clear-glow-pickup");
                                    oblique("clear-glow-pickup");
                                    // The same without the glow, to compare.
                                    bench.renderer.craftGlow(false);
                                    bench.renderer.pointer(ps);
                                    bench.renderer.source(over, false, 0, wl);
                                    bench.renderer.prepareFrame(k / 60.0);
                                    eyes("clear-noglow-pickup");
                                    oblique("clear-noglow-pickup");
                                    bench.renderer.craftGlow(true);
                                    // Put the glow back as it was (no lag through the
                                    // frame without it).
                                    bench.renderer.source(c, false, 0, wl);
                                    bench.renderer.prepareFrame(k / 60.0);
                                    both("[vr-bench] stage clear: sprite %d (sheet %d, %.0fx%.0f) "
                                         "pasted on the deck over the glow at frame %d: see "
                                         "clear-glow-pickup\n",
                                         d.spriteId, d.sheet, d.width, d.height, k);
                                }
                            }
                        }
                        both("[vr-bench] stage clear pointer from tick %d (stage 1): shown on %d "
                             "of %d frames, core up to %.2f m, end off the deck point under the "
                             "craft by at most %.4f m while it's there, no craft from frame %d; "
                             "every 24 frames frame:core lift cm/presence/beam end off the deck "
                             "cm (- no craft, ! hidden):%s\n",
                             exitAt, frames - hidden, frames, topLift, worstFollow, ended,
                             trace.c_str());
                        both("[vr-bench] stage clear rise: core up to %.2f cm (deck_craft_rise "
                             "%.2f m, reach %.2f m, so %.2f cm), %.2f cm at a quarter of the exit "
                             "and %.2f cm at half, largest step in one frame %.3f cm in the first "
                             "half and %.3f cm in the second, largest drop %.4f cm, glow up to "
                             "%.3f (deck_craft_glow %.2f), largest glow change in one frame %.4f; "
                             "every 6 frames frame:lift cm/glow/glow radius mm:%s\n",
                             topLift * 100, base.craftRise, base.effectReach(3), rise * 100,
                             liftQuarter * 100, liftHalf * 100, stepEarly * 100, stepLate * 100,
                             -worstDrop * 100, topGlow, base.craftGlow, worstGlow, curve.c_str());
                        // All the way up (the reach at the defaults), never down, slow
                        // at first (under 10% of the way at a quarter of the exit, under
                        // 35% at half) and faster later (u squared: 1.8 times the first
                        // half's top speed by 90%), no more than 0.5 cm a frame at 60 Hz
                        // (2 cm a tick, 6 frames a tick, at the top speed).
                        failures += hidden > 0 || worstFollow > .005f ||
                                    topLift < .97f * rise || topLift > rise + 1.e-4f ||
                                    worstDrop < -1.e-5f || liftQuarter < 0 ||
                                    liftQuarter > .1f * rise || liftHalf > .35f * rise ||
                                    stepLate < 1.5f * stepEarly || worstStep > .005f ||
                                    worstGlow > .02f;
                        bench.renderer.pointer({});

                        // The same exit at the Frame's display rates, the game running at
                        // 60 Hz underneath and the exit moving on every 6 game frames, so
                        // the height comes in 2 cm stairs near the top before the display
                        // lags. The largest step in one frame, and the largest change from
                        // one frame's step to the next: an unsmoothed stair would change
                        // by 2 cm, and the warp-in's 40 ms lags would leave about 0.06 cm
                        // at 120 Hz (the speed pulsing by a third every tick).
                        for (const int hz : {90, 120}) {
                            auto h = makeGame();
                            h->start(1);
                            for (int tick = 1; tick < exitAt - 10; ++tick)
                                h->step(input(tick));
                            Canvas hc;
                            vr::DeckLayout hl{};
                            int ticks = 0, seen = 0;
                            float top = 0, last = -1, lastStep = 0, bigStep = 0, bigChange = 0,
                                  drop = 0;
                            bool was = false;
                            std::string steps;
                            for (int f = 0; f < 16 * hz; ++f) {
                                const int due = int(int64_t(f) * 60 / hz) + 1;
                                bool leaving = false;
                                while (ticks < due) {
                                    ++ticks;
                                    h->step(input(exitAt - 10 + ticks - 1));
                                    h->renderNative(false, false);
                                    hc = h->worldCanvas();
                                    hl = vr::worldLayout(h->player().worldWidth(),
                                                         h->player().worldHeight(),
                                                         h->canvas().height());
                                }
                                leaving = h->player().reverseTransition;
                                bench.renderer.source(hc, false, 0, hl);
                                bench.renderer.prepareFrame(f / double(hz));
                                const auto &s = bench.renderer.stats();
                                const bool craft = s.craftX >= 0 && leaving;
                                if (craft) {
                                    if (was && last >= 0) {
                                        const float step = s.craftLift - last;
                                        bigStep = std::max(bigStep, step);
                                        drop = std::min(drop, step);
                                        if (seen > 1)
                                            bigChange = std::max(bigChange,
                                                                 std::abs(step - lastStep));
                                        lastStep = step;
                                    }
                                    ++seen;
                                    top = std::max(top, s.craftLift);
                                    if (seen % (hz / 2) == 1) {
                                        char item[32];
                                        std::snprintf(item, sizeof item, " %.2f", s.craftLift * 100);
                                        steps += item;
                                    }
                                    last = s.craftLift;
                                } else if (was)
                                    break;
                                was = craft;
                            }
                            both("[vr-bench] stage clear rise at %d Hz: %d frames, core up to "
                                 "%.2f cm, largest step in one frame %.3f cm, largest change "
                                 "between steps %.4f cm, largest drop %.4f cm; every 0.5 s, "
                                 "cm:%s\n",
                                 hz, seen, top * 100, bigStep * 100, bigChange * 100, -drop * 100,
                                 steps.c_str());
                            // At its top speed (2 cm a tick, 10 ticks a second) it moves
                            // 0.17 cm a frame at 120 Hz and 0.22 at 90; the steps change
                            // by under a fiftieth of a centimetre from frame to frame.
                            failures += seen < 5 * hz || top < .97f * rise ||
                                        top > rise + 1.e-4f || drop < -1.e-5f ||
                                        bigStep > (hz == 120 ? .0025f : .0033f) ||
                                        bigChange > (hz == 120 ? .0002f : .0003f);
                        }
                    }
                }

                // The sound pulse: the game's own sounds through the real mixer
                // (offline, no device) from 300 ticks before the death to its end,
                // then 1.5 s of silence; the pointer light it gives at 120 Hz.
                if (deathStart) {
                    Audio audio(argv[1], false, false);
                    auto g = makeGame();
                    std::FILE *trace = std::fopen((out / "audio-trace.txt").string().c_str(), "w");
                    if (trace)
                        std::fprintf(trace, "# seconds rms drive pulse light event\n");
                    vr::SoundPulse pulse;
                    std::vector<float> block(480); // 5 ms of stereo at 48 kHz
                    // To the end of the death's 600 ticks, then 3 s with no new sounds.
                    const int from = deathStart - 300, to = deathStart + 600;
                    double audioSeconds = 0, nextFrame = 0;
                    float lastLight = -1, worstStep = 0, top = 0;
                    int frames = 0;
                    double lightShots = 0, lightBoom = 0, lightQuiet = 0;
                    int nShots = 0, nBoom = 0, nQuiet = 0;
                    for (int tick = 1; tick <= to + 600; ++tick) {
                        std::string event;
                        if (tick <= to) {
                            stepSeek(*g, tick);
                            if (tick >= from)
                                for (int sound : g->sounds()) {
                                    audio.play(size_t(sound));
                                    event += (event.empty() ? "" : ",") + std::to_string(sound);
                                }
                        }
                        if (tick < from)
                            continue;
                        audio.render(block.data(), int(block.size()));
                        audioSeconds += .005;
                        while (nextFrame <= audioSeconds) {
                            const float p = pulse.step(audio.level(), 1.f / 120);
                            const float light = .55f + .45f * base.pointerPulse * p;
                            if (lastLight >= 0)
                                worstStep = std::max(worstStep, std::abs(light - lastLight));
                            lastLight = light;
                            top = std::max(top, light);
                            const int at = tick - from;
                            if (tick < deathStart)
                                lightShots += light, ++nShots;
                            else if (tick < deathStart + 120)
                                lightBoom += light, ++nBoom;
                            else if (tick > to + 300)
                                lightQuiet += light, ++nQuiet;
                            if (trace)
                                std::fprintf(trace, "%.4f %.4f %.3f %.3f %.3f %s\n", nextFrame,
                                             audio.level(), vr::SoundPulse::drive(audio.level()),
                                             p, light, event.c_str());
                            (void)at;
                            event.clear();
                            nextFrame += 1. / 120;
                            ++frames;
                        }
                    }
                    if (trace)
                        std::fclose(trace);
                    both("[vr-bench] sound pulse over %d frames at 120 Hz (pulse %.2f): light "
                         "mean %.3f while firing, %.3f in the 0.6 s after the death, %.3f in "
                         "the last 1.5 s of silence; top %.3f, largest change in one frame %.4f\n",
                         frames, base.pointerPulse, nShots ? lightShots / nShots : 0.,
                         nBoom ? lightBoom / nBoom : 0., nQuiet ? lightQuiet / nQuiet : 0., top,
                         worstStep);
                }
#endif
                if (roundLog)
                    std::fclose(roundLog);
                roundActive = false;
                if (roundOnly)
                    return failures ? 1 : 0;
            }

            // CPU per XR frame for the whole world: the game's world canvas (the
            // host's s.draw()), then the renderer's build and upload. Medians.
            {
                bench.renderer.placement(base);
                std::vector<double> drawMs, buildMs, uploadMs;
                uint64_t content = 0;
                for (int i = 0; i < 120; ++i) {
                    const auto t0 = SDL_GetTicksNS();
                    game->renderNative(false, false);
                    const Canvas w = game->worldCanvas();
                    const auto t1 = SDL_GetTicksNS();
                    bench.renderer.source(w, false, (i % 60) / 60., layout);
                    bench.renderer.prepareFrame(0);
                    drawMs.push_back(double(t1 - t0) / 1.e6);
                    buildMs.push_back(bench.renderer.stats().buildMs);
                    uploadMs.push_back(bench.renderer.stats().uploadMs);
                    content = content * 31 + bench.renderer.contentHash();
                }
                glFinish();
                auto median = [](std::vector<double> v) {
                    std::sort(v.begin(), v.end());
                    return v[v.size() / 2];
                };
                std::printf("[vr-bench] cpu whole world: %zu beams, %zu sprite vertices, game %.2f ms, "
                            "build %.2f ms, upload %.2f ms (medians of 120), content %016llx\n",
                            bench.renderer.stats().beams, bench.renderer.stats().spriteVertices,
                            median(drawMs), median(buildMs), median(uploadMs),
                            static_cast<unsigned long long>(content));
            }

            // Per-eye GPU time at 2160x2160, read from timer queries a few frames
            // later (never a finish per pass). The old panning view is timed too,
            // for a relative comparison.
            game->renderNative(false, true);
            const Canvas panning = game->canvas();
            // The last pass is the whole world again with full-reach beam quads, for
            // the tight-footprint ratio.
            for (int which = 0; which < 5; ++which) {
                if (which == 4 && burstWorld.draws().empty())
                    continue;
                const float pitch = which == 1 ? 45.f : 0.f;
                bench.renderer.tightBeams(which != 3);
                auto p = base;
                p.deckPitch = pitch;
                bench.renderer.placement(p);
                bench.timer.samples[0].clear();
                bench.timer.samples[1].clear();
                const auto start = SDL_GetTicksNS();
                const int frames = 40;
                for (int i = 0; i < frames; ++i) {
                    if (which == 4)
                        bench.frame(burstWorld, false, {seated, 0, 0}, 1.f, true, layout);
                    else if (which != 2)
                        bench.frame(world, false, {seated, 0, pitch ? -22.5f : 0.f}, 1.f, true,
                                    layout);
                    else
                        bench.frame(panning, false, {seated, 0, 0}, 1.f, true);
                }
                glFinish();
                const double wall = double(SDL_GetTicksNS() - start) / 1.e6 / frames;
                bench.timer.collect(true);
                const char *what = which < 2    ? "whole world"
                                   : which == 2 ? "panning view (old)"
                                   : which == 3 ? "whole world, full-reach quads"
                                                : "craft break-up moment";
                if (bench.timer.available) {
                    auto median = [](std::vector<double> v) {
                        std::sort(v.begin(), v.end());
                        return v.empty() ? 0. : v[v.size() / 2];
                    };
                    std::printf("[vr-bench] gpu %s pitch %.0f: %zu beams, eye=%.2f/%.2f ms (median "
                                "of %zu/%zu timer queries), %.2f ms wall per frame\n",
                                what, pitch, bench.renderer.stats().beams,
                                median(bench.timer.samples[0]), median(bench.timer.samples[1]),
                                bench.timer.samples[0].size(), bench.timer.samples[1].size(), wall);
                } else
                    std::printf("[vr-bench] gpu %s pitch %.0f: %zu beams, no "
                                "GL_EXT_disjoint_timer_query; %.2f ms wall per two-eye frame\n",
                                what, pitch, bench.renderer.stats().beams, wall);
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
