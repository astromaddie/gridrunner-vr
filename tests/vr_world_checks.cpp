// The VR whole-world presentation (Game::worldCanvas) must never touch game
// state. Two identical sessions, one of them asked for the world view after
// every tick, must stay identical tick for tick. The hash reads fields, not raw
// struct bytes, so padding can't make it flaky (see display_isolation on Linux).
#include "grpp/game.hpp"
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
using namespace grpp;
namespace grpp {
struct NativeRateTests {
    static uint64_t hash(const Game &g) {
        uint64_t h = 1469598103934665603ull;
        auto add = [&](int64_t v) {
            for (int i = 0; i < 8; ++i) {
                h ^= uint64_t(v >> (i * 8)) & 255u;
                h *= 1099511628211ull;
            }
        };
        for (size_t i = 0; i < EntityPool::Capacity; ++i) {
            const auto &e = g.pool_.at(i);
            for (int64_t v : {int64_t(e.behavior), int64_t(e.drawing), int64_t(e.sprite),
                              int64_t(e.x), int64_t(e.y), int64_t(e.depth), int64_t(e.vx),
                              int64_t(e.vy), int64_t(e.heading), int64_t(e.scale),
                              int64_t(e.flags), int64_t(e.hitFlash), int64_t(e.historyCursor),
                              int64_t(e.animation), int64_t(e.life), int64_t(e.targetX),
                              int64_t(e.targetY), int64_t(e.commandOrHealth)})
                add(v);
            add(int64_t(e.colorPhase * 4096.f));
            for (const auto &p : e.history)
                for (int64_t v : {int64_t(p.x), int64_t(p.y), int64_t(p.scale)})
                    add(v);
        }
        const auto &p = g.player_;
        for (int64_t v : {int64_t(p.worldX), int64_t(p.worldY), int64_t(p.transitionTicks),
                          int64_t(p.bombActive), int64_t(p.bombTicks), int64_t(p.beamTarget),
                          int64_t(p.beamMode), int64_t(p.sheepPower), int64_t(p.scoreClock),
                          int64_t(p.shotCountdown), int64_t(p.fireParity)})
            add(v);
        add(g.combatState_.score);
        for (int v : {g.frame_, g.lives_, g.deaths_, g.stagesCleared_, int(g.stage_), int(g.phase_),
                      int(g.nativePhase_), g.clearTicks_, g.introTicks_, g.backgroundAdvance_})
            add(v);
        add(g.random_.state());
        add(g.effects_.state());
        for (int sound : g.sounds_)
            add(sound);
        return h;
    }
};
} // namespace grpp
int main(int argc, char **argv) {
    try {
        if (argc != 2)
            throw std::runtime_error("Usage: vr_world_checks ASSETS");
        for (bool arse : {false, true}) {
            Assets plainAssets, viewedAssets;
            plainAssets.load(argv[1]);
            viewedAssets.load(argv[1]);
            auto plain = std::make_unique<Game>(plainAssets),
                 viewed = std::make_unique<Game>(viewedAssets);
            size_t draws = 0, effects = 0, screen = 0;
            for (auto *g : {plain.get(), viewed.get()}) {
                g->arse(arse);
                g->stageBackgrounds(true);
                g->setNativeRate(true, 6);
                g->deferPresentation(true);
                g->start(8);
            }
            constexpr int count = 4000;
            for (int n = 0; n < count; ++n) {
                const LogicalInput input{120 + int(100 * std::sin(n * .004)),
                                         240 + int(60 * std::sin(n * .0023)),
                                         n % 1400 < 30 ? 0x20u : 0u, n % 1400 < 30 ? 0x20u : 0u};
                plain->step(input);
                viewed->step(input);
                const auto before = NativeRateTests::hash(*viewed);
                viewed->renderNative(false, false);
                const Canvas world = viewed->worldCanvas();
                if (NativeRateTests::hash(*viewed) != before)
                    throw std::runtime_error("worldCanvas mutated game state");
                if (NativeRateTests::hash(*plain) != before)
                    throw std::runtime_error("VR world presentation changed the simulation");
                if (world.width() != viewed->player().worldWidth() ||
                    world.height() != viewed->player().worldHeight())
                    throw std::runtime_error("World canvas isn't the world's size");
                draws += world.draws().size();
                for (const auto &d : world.draws()) {
                    effects += d.vrLayer >= VrLayer::Effect1 && d.vrLayer <= VrLayer::Effect3;
                    screen += d.vrLayer == VrLayer::Screen;
                }
            }
            if (!effects || !screen)
                throw std::runtime_error("No effect or screen layers in the world view");
            std::cout << (arse ? "Arse on Fire" : "Standard") << ": " << count
                      << " identical state hashes with the world view drawn every tick, " << draws
                      << " world draws, " << effects << " effect draws, " << screen
                      << " screen draws\n";
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
