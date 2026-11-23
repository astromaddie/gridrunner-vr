#pragma once
// The two-eye probe: each eye clears to its own colour with a corner marker,
// and a flat playfield panel stands 1.5 m ahead with a dot where the
// controller points. It proves the swapchains, the per-eye matrices, the
// #version 300 es shader path on desktop GL and the aim ray, before the
// diorama renderer plugs into the same seam.
#include "grpp/vr_view.hpp"
#include <functional>
#include <utility>

namespace grpp::vr {

class ProbeRenderer final : public EyeRenderer {
  public:
    // fieldSize returns the current edition's logical viewport (240x320 or 400x400).
    ProbeRenderer(std::function<std::pair<int, int>()> fieldSize, float eyeHeight);
    ~ProbeRenderer() override;
    void prepareFrame(double predictedDisplaySeconds) override;
    void renderEye(int eye, const EyeView &view) override;
    bool playfieldPoint(const Ray &ray, float &x, float &y) const override;
    // Where the game's pointer is, in logical coordinates, for the dot.
    void pointer(float x, float y, bool held) {
        pointerX_ = x;
        pointerY_ = y;
        held_ = held;
    }

  private:
    void panel(float &width, float &height) const;
    std::function<std::pair<int, int>()> fieldSize_;
    unsigned program_ = 0, vao_ = 0, buffer_ = 0;
    int mvp_ = -1, color_ = -1;
    float pointerX_ = -1, pointerY_ = -1;
    bool held_ = false;
    double time_ = 0;
    float eyeHeight_ = 1.2f;
};

} // namespace grpp::vr
