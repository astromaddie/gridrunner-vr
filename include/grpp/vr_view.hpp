#pragma once
// The seam between the VR host (OpenXR, input, frame loop) and the stereo
// diorama renderer. The host owns the frame: it steps the game by its own
// cadence, calls prepareFrame once per XR frame, then renderEye once per eye.
// Only used when GRPP_VR is on.
#include <cstdint>

namespace grpp::vr {

// Stage space in metres, right-handed: +X right, +Y up, -Z forward (OpenXR).
// Matrices are column-major, as OpenGL takes them.
struct EyeView {
    float view[16];       // stage to eye
    float projection[16]; // eye to clip, GL clip space (z in -1..1)
    float eyePosition[3]; // in stage space
    uint32_t framebuffer; // GL framebuffer for this eye's swapchain image
    int width = 0, height = 0;
};

struct Ray {
    float origin[3];
    float direction[3]; // unit length, stage space
};

// The menu pointer: the right hand's aim pose at the frame's predicted display
// time (the pose playfieldPoint is asked about), and whether to draw it.
struct PointerState {
    bool visible = false;
    Ray aim{};
};

class EyeRenderer {
  public:
    virtual ~EyeRenderer() = default;
    // Once per XR frame, before prepareFrame. Renderers without a pointer ignore it.
    virtual void pointer(const PointerState &) {}
    // Rebuilds only the pointer from the latest pointer() against the frame
    // prepareFrame already built, for a host that prepares a frame ahead.
    virtual void refreshPointer() {}
    // Once per XR frame, before either eye. Builds everything both eyes share
    // from the game's current presentation state. Never advances the game.
    virtual void prepareFrame(double predictedDisplaySeconds) = 0;
    virtual void renderEye(int eye, const EyeView &view) = 0;
    // Where a controller ray meets the playfield, in the deck's logical
    // coordinates (the diorama's deck is the whole world: 480x640, 800x800 in
    // Arse on Fire; the host maps that back to the game's coordinates).
    // Returns false when the ray misses or points away.
    virtual bool playfieldPoint(const Ray &ray, float &x, float &y) const = 0;
};

} // namespace grpp::vr
