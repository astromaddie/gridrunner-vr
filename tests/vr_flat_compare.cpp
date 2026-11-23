// Flat Enhanced against a VR eye (GRPP_VR desktop tool). Renders the same
// moment through the real GlesRenderer (720x960, 3 px per logical pixel) and
// through the diorama from the design eye, yaw 0, pitch 0, with the eye's
// field set so the flat view's part of the deck is 960 px tall. Crops that part
// out of the eye, writes flat | VR side by side and prints measured differences:
// grid light (grid-only renders), line width across one beam, mean colour.
#include "gles_renderer.hpp"
#include "grpp/background.hpp"
#include "grpp/frontend.hpp"
#include "grpp/phosphor.hpp"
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
#include <unordered_map>
#include <vector>
#include <zlib.h>

using namespace grpp;

namespace {
constexpr int FlatW = 720, FlatH = 960, Eye = 2160;
void check(bool ok, const std::string &message) {
    if (!ok)
        throw std::runtime_error(message);
}
struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    const uint8_t *at(int x, int y) const { return &rgb[(size_t(y) * w + x) * 3]; }
};
void writePng(const std::filesystem::path &path, const Picture &image) {
    std::vector<uint8_t> raw;
    for (int y = 0; y < image.h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), image.rgb.begin() + size_t(y) * image.w * 3,
                   image.rgb.begin() + size_t(y + 1) * image.w * 3);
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
    const int w = image.w, h = image.h;
    chunk("IHDR", {uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w), uint8_t(h >> 24),
                   uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, 2, 0, 0, 0});
    chunk("IDAT", packed);
    chunk("IEND", {});
    check(bool(out), "Cannot write " + path.string());
}
Picture readPpm(const std::filesystem::path &p) {
    std::ifstream in(p, std::ios::binary);
    std::string magic;
    Picture image;
    int max = 0;
    in >> magic >> image.w >> image.h >> max;
    in.get();
    image.rgb.resize(size_t(image.w) * image.h * 3);
    in.read(reinterpret_cast<char *>(image.rgb.data()), std::streamsize(image.rgb.size()));
    check(bool(in), "Incomplete " + p.string());
    return image;
}

struct Target {
    unsigned texture = 0, framebuffer = 0;
    Target() {
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, Eye, Eye, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "eye target");
    }
    Picture read() const {
        std::vector<uint8_t> rgba(size_t(Eye) * Eye * 4);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, Eye, Eye, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        Picture image{Eye, Eye, std::vector<uint8_t>(size_t(Eye) * Eye * 3)};
        for (int y = 0; y < Eye; ++y)
            for (int x = 0; x < Eye; ++x)
                for (int c = 0; c < 3; ++c)
                    image.rgb[(size_t(y) * Eye + x) * 3 + c] =
                        rgba[(size_t(Eye - 1 - y) * Eye + x) * 4 + c];
        return image;
    }
};

// The eye at the design eye, looking straight at the deck (pitch 0, yaw 0).
vr::EyeView designView(const vr::DeckFrame &f, float tanHalf, unsigned framebuffer) {
    vr::EyeView v{};
    const vr::Vec3 e = f.designEye;
    for (int i = 0; i < 16; ++i)
        v.view[i] = v.projection[i] = 0;
    v.view[0] = v.view[5] = v.view[10] = v.view[15] = 1;
    v.view[12] = -e.x, v.view[13] = -e.y, v.view[14] = -e.z;
    const float n = .05f, far = 100.f;
    v.projection[0] = v.projection[5] = 1 / tanHalf;
    v.projection[10] = -(far + n) / (far - n);
    v.projection[11] = -1;
    v.projection[14] = -2 * far * n / (far - n);
    v.eyePosition[0] = e.x, v.eyePosition[1] = e.y, v.eyePosition[2] = e.z;
    v.framebuffer = framebuffer;
    v.width = v.height = Eye;
    return v;
}

// The deck rectangle [x0, x0 + w] x [y0, y0 + h] (deck logical units) out of the
// eye, bilinearly resampled to the flat picture's size.
Picture crop(const Picture &eye, const vr::DioramaPlacement &p, const vr::DeckFrame &f, float tanHalf,
           float x0, float y0, float w, float h) {
    const float focal = Eye * .5f / tanHalf, metre = f.width / float(f.logicalWidth);
    auto px = [&](float x) { return Eye * .5f + (x - f.logicalWidth * .5f) * metre * focal / p.deckDistance; };
    auto py = [&](float y) { return Eye * .5f + (y - f.logicalHeight * .5f) * metre * focal / p.deckDistance; };
    const float ax = px(x0), ay = py(y0), bx = px(x0 + w), by = py(y0 + h);
    Picture out{FlatW, FlatH, std::vector<uint8_t>(size_t(FlatW) * FlatH * 3)};
    for (int y = 0; y < FlatH; ++y)
        for (int x = 0; x < FlatW; ++x) {
            const float sx = ax + (x + .5f) * (bx - ax) / FlatW - .5f,
                        sy = ay + (y + .5f) * (by - ay) / FlatH - .5f;
            const int ix = std::clamp(int(std::floor(sx)), 0, Eye - 2),
                      iy = std::clamp(int(std::floor(sy)), 0, Eye - 2);
            const float fx = std::clamp(sx - ix, 0.f, 1.f), fy = std::clamp(sy - iy, 0.f, 1.f);
            for (int c = 0; c < 3; ++c) {
                const float v = eye.at(ix, iy)[c] * (1 - fx) * (1 - fy) +
                                eye.at(ix + 1, iy)[c] * fx * (1 - fy) +
                                eye.at(ix, iy + 1)[c] * (1 - fx) * fy +
                                eye.at(ix + 1, iy + 1)[c] * fx * fy;
                out.rgb[(size_t(y) * FlatW + x) * 3 + c] = uint8_t(std::lround(v));
            }
        }
    return out;
}
Picture sideBySide(const Picture &a, const Picture &b) {
    Picture out{a.w * 2 + 8, a.h, std::vector<uint8_t>(size_t(a.w * 2 + 8) * a.h * 3, 64)};
    for (int y = 0; y < a.h; ++y) {
        std::copy_n(a.at(0, y), a.w * 3, &out.rgb[size_t(y) * out.w * 3]);
        std::copy_n(b.at(0, y), b.w * 3, &out.rgb[(size_t(y) * out.w + a.w + 8) * 3]);
    }
    return out;
}
struct Stats {
    double mean[3]{}, lit = 0, light = 0;
};
Stats stats(const Picture &image) {
    Stats s;
    for (int y = 0; y < image.h; ++y)
        for (int x = 0; x < image.w; ++x) {
            const auto *p = image.at(x, y);
            for (int c = 0; c < 3; ++c)
                s.mean[c] += p[c];
            s.light += p[0] + p[1] + p[2];
            s.lit += p[0] + p[1] + p[2] > 24;
        }
    const double n = double(image.w) * image.h;
    for (auto &m : s.mean)
        m /= n;
    s.light /= n;
    s.lit /= n;
    return s;
}
// Full width at half maximum of the light across a horizontal line through
// row y, averaged over columns [x0, x1).
double fwhmAcross(const Picture &image, int x0, int x1, int yc) {
    double total = 0;
    int count = 0;
    for (int x = x0; x < x1; ++x) {
        std::vector<double> v;
        for (int y = yc - 16; y <= yc + 16; ++y) {
            const auto *p = image.at(x, y);
            v.push_back(double(p[0]) + p[1] + p[2]);
        }
        const double peak = *std::max_element(v.begin(), v.end());
        if (peak < 30)
            continue;
        // Sub-pixel crossings of half the peak on both sides of the maximum.
        const size_t m = size_t(std::max_element(v.begin(), v.end()) - v.begin());
        double left = double(m), right = double(m);
        for (size_t i = m; i > 0; --i)
            if (v[i - 1] < peak / 2) {
                left = double(i) - (v[i] - peak / 2) / (v[i] - v[i - 1]);
                break;
            }
        for (size_t i = m; i + 1 < v.size(); ++i)
            if (v[i + 1] < peak / 2) {
                right = double(i) + (v[i] - peak / 2) / (v[i] - v[i + 1]);
                break;
            }
        total += right - left;
        ++count;
    }
    return count ? total / count : 0;
}
Canvas gridOnly(const Canvas &source) {
    Canvas g;
    g.dimensions(source.width(), source.height());
    auto grid = source.decorativeGrid();
    if (!grid.valid)
        return g;
    for (size_t i = grid.first; i < grid.last; ++i)
        g.appendDraw(source.draws()[i]);
    grid.last -= grid.first;
    grid.first = 0;
    g.decorativeGrid(grid);
    return g;
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::cout << std::unitbuf;
        check(argc >= 3, "usage: grpp_vr_compare ASSETS OUTPUT");
        const std::filesystem::path out = argv[2];
        std::filesystem::create_directories(out);
        check(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        auto *window = SDL_CreateWindow("VR flat compare", FlatW, FlatH,
                                        SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        check(window, SDL_GetError());
        Assets assets;
        assets.load(argv[1]);
        {
            GlesRenderer flat(window, assets);
            int ww = 0, wh = 0;
            SDL_GetWindowSizeInPixels(window, &ww, &wh);
            check(ww == FlatW && wh == FlatH, "flat window isn't 720x960");
            vr::DioramaPlacement placement;
            placement.applyEnvironment(); // GRPP_VR_DECK_*, e.g. the tunnel off
            vr::DioramaRenderer diorama(assets, placement, [](const char *name) {
                return reinterpret_cast<void *>(SDL_GL_GetProcAddress(name));
            });
            Target eye;
            // One scene: the flat canvas, the VR canvas and its layout, and the
            // deck rectangle the flat view covers.
            auto compare = [&](const std::string &name, const Canvas &flatCanvas,
                               const Canvas &vrCanvas, const vr::DeckLayout &layout, float x0,
                               float y0, float w, float h, bool save = true) {
                const auto ppm = out / (name + "-flat.ppm");
                flat.present(flatCanvas, assets, false, true, Aspect::Fit, ppm, 0, 0, false, false);
                const Picture flatImage = readPpm(ppm);
                std::filesystem::remove(ppm);
                diorama.source(vrCanvas, false, 0, layout);
                diorama.prepareFrame(0);
                const auto &f = diorama.frame();
                const auto &p = diorama.placement();
                // Field set so h deck units come out FlatH pixels tall.
                const float metres = h * f.height / float(f.logicalHeight);
                const float focal = FlatH * p.deckDistance / metres, tanHalf = Eye * .5f / focal;
                diorama.renderEye(0, designView(f, tanHalf, eye.framebuffer));
                const Picture vrImage = crop(eye.read(), p, f, tanHalf, x0, y0, w, h);
                if (save)
                    writePng(out / (name + "-sbs.png"), sideBySide(flatImage, vrImage));
                const auto a = stats(flatImage), b = stats(vrImage);
                std::printf("[compare] %-14s mean RGB flat %5.1f %5.1f %5.1f  VR %5.1f %5.1f %5.1f"
                            "  light x%.3f  lit px flat %.4f VR %.4f  beams %zu\n",
                            name.c_str(), a.mean[0], a.mean[1], a.mean[2], b.mean[0], b.mean[1],
                            b.mean[2], a.light > 0 ? b.light / a.light : 0., a.lit, b.lit,
                            diorama.stats().beams);
                return std::pair<Picture, Picture>{flatImage, vrImage};
            };
            auto panel = [&](const std::string &name, const Canvas &c) {
                const auto l = vr::panelLayout(480, 640, c.width(), c.height());
                compare(name, c, c, l, l.originX, l.originY, l.scale * c.width(),
                        l.scale * c.height());
            };

            // Frontend: splash, title (main), a menu (about), level select.
            {
                Frontend f(assets, std::filesystem::path{});
                f.editionMenu(true);
                auto step = [&](FrontendInput i = FrontendInput{}) {
                    const auto initial = f.view();
                    auto rev = f.assetRevision();
                    f.step(i);
                    if (f.assetRevision() != rev) {
                        flat.reloadPages(assets);
                        diorama.reloadPages(assets);
                    }
                    (void)initial;
                };
                auto click = [&](size_t item) {
                    if (f.view() == FrontendView::Main) {
                        const size_t actions[] = {3, 4, 0, 2, 5, 5};
                        item = actions[item];
                    }
                    const auto &r = f.menuBounds().at(item);
                    FrontendInput i;
                    i.pointer = {(r[0] + r[2]) / 2, (r[1] + r[3]) / 2, 0, 0};
                    i.pointerActive = true;
                    i.pointerReleased = true;
                    step(i);
                };
                auto back = [&]() {
                    FrontendInput i;
                    i.back = true;
                    step(i);
                };
                step();
                for (int i = 0; i < 40; ++i)
                    step();
                panel("splash", f.canvas());
                click(0);
                for (int i = 0; i < 20; ++i)
                    step();
                panel("title", f.canvas());
                click(0);
                panel("menu-about", f.canvas());
                for (size_t doc = 0; doc < 4; ++doc) {
                    click(doc);
                    for (int p = 0; p < 12 && f.view() == FrontendView::Reader; ++p)
                        click(1);
                }
                back();
                click(1);
                click(0);
                click(0);
                click(4);
                click(0);
                click(1);
                click(1);
                back();
                click(2);
                check(f.view() == FrontendView::Level, "level select not reached");
                panel("level-select", f.canvas());
            }

            // Play: stage 8 to a busy mid-wave moment, then on to a death.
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
            auto play = [&](const std::string &name, Game &g, bool grid) {
                diorama.reloadPages(assets);
                flat.reloadPages(assets);
                // As the app does: flat Enhanced draws the actors into the panning
                // view; the VR world view draws them itself.
                g.renderNative(false, true);
                const Canvas view = g.canvas();
                g.renderNative(false, false);
                const Canvas world = g.worldCanvas();
                const auto layout = vr::worldLayout(g.player().worldWidth(),
                                                    g.player().worldHeight(), view.height());
                const float camX = float(g.player().worldX) / 65536.f,
                            camY = float(g.player().worldY) / 65536.f;
                compare(name, view, world, layout, camX, camY, float(view.width()),
                        float(view.height()));
                if (grid) {
                    // The grid alone, its light compared directly: the world's grid
                    // (centred camera) and the panning view's own grid on the deck,
                    // which is the flat lattice exactly.
                    compare(name + "-grid", gridOnly(view), gridOnly(world), layout, camX, camY,
                            float(view.width()), float(view.height()));
                    compare(name + "-grid-same", gridOnly(view), gridOnly(view),
                            vr::worldLayout(480, 640, view.height()), 0, 0, float(view.width()),
                            float(view.height()));
                    // What the flat Enhanced path has to aggregate: it draws the grid
                    // on the GPU (mode 12), so its canvas has no CPU grid dots left.
                    const Canvas flatSampled = resampleDecoration(view, 0, 12);
                    size_t flatDots = 0;
                    for (const auto &d : flatSampled.draws())
                        flatDots += d.sheet == -3 && d.decorative && d.patternedBeam &&
                                    d.x == d.endX && d.y == d.endY;
                    // The diorama's CPU grid (compact 3), and how many faint dots
                    // would share a pixel with another at the Frame's density
                    // (about 1.7 px a logical pixel on the deck) seen from the design eye.
                    Canvas g3;
                    drawPreciseBackground(g3, world.decorativeGrid(), 0, 3);
                    size_t dots = 0, faint = 0, merged = 0;
                    std::unordered_map<uint64_t, int> bins;
                    for (const auto &d : g3.draws()) {
                        if (!(d.decorative && d.patternedBeam && d.x == d.endX && d.y == d.endY))
                            continue;
                        ++dots;
                        const auto c = expand565(d.color, false);
                        const float light = std::max({c.r, c.g, c.b}) / 255.f * d.energy * 2.5f;
                        if (light * BeamIntensity >= .01f)
                            continue;
                        ++faint;
                        const uint64_t key = (uint64_t(uint32_t(int(std::floor(d.x * 1.67f)))) << 32) |
                                             uint32_t(int(std::floor(d.y * 1.67f)));
                        merged += bins[key]++ > 0;
                    }
                    std::printf("[compare] %s grid dots: flat Enhanced canvas %zu; VR compact 3 %zu, "
                                "faint %zu, sharing a pixel %zu\n",
                                name.c_str(), flatDots, dots, faint, merged);
                }
                std::printf("[compare] %s: camera %.1f %.1f in a %dx%d world\n", name.c_str(),
                            double(camX), double(camY), world.width(), world.height());
            };
            {
                auto g = makeGame();
                for (int tick = 1; tick <= 1500; ++tick)
                    g->step(input(tick));
                play("busy-mid-wave", *g, true);
                // A death: the craft breaking up counts transitionTicks up to 100
                // (a life goes at the end); the exit and warp-in count below 0.
                // Taken a fifth of the way in, pieces flying and Got You! up.
                bool died = false;
                for (int tick = 1501; tick <= 60000; ++tick) {
                    g->step(input(tick));
                    if (g->player().transitionTicks >= 20 && !g->player().reverseTransition) {
                        play("death", *g, false);
                        died = true;
                        break;
                    }
                }
                check(died, "no death reached");
            }

            // Line width: one horizontal beam, flat and on the deck.
            {
                Canvas line;
                line.dimensions(240, 320);
                line.beam(40, 160, 200, 160, 0x07ff, 1, 1);
                const auto l = vr::worldLayout(480, 640, 320);
                const auto [a, b] = compare("line", line, line, l, 0, 0, 240, 320, false);
                (void)l;
                const double fa = fwhmAcross(a, 200, 520, 480), fb = fwhmAcross(b, 200, 520, 480);
                // A logical pixel is 3 flat pixels; on the deck it's 2.5 mm at 1.5 m.
                const double degreesPerPixel =
                    std::atan(1.2 / 480. / 1.5) * 180 / 3.14159265358979 / 3;
                std::printf("[compare] line FWHM flat %.2f px, VR %.2f px (%.3f deg), ratio %.3f\n",
                            fa, fb, fb * degreesPerPixel, fa > 0 ? fb / fa : 0.);
            }
        }
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "vr compare: " << e.what() << "\n";
        return 1;
    }
}
