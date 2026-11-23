#pragma once
// OpenXR host for the Steam Frame build (GRPP_VR). Owns the instance, the
// session, the eye swapchains, the controller actions and the frame loop.
// The game keeps its own cadence; this only paces presentation through
// xrWaitFrame and hands each frame to an EyeRenderer.
#include "grpp/vr_view.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct SDL_Window;

namespace grpp::vr {

// Controller state in the game's own gamepad terms, sampled once per XR frame.
struct PadState {
    bool south = false, east = false, west = false, north = false;
    bool start = false, view = false;
    bool dpadUp = false, dpadDown = false, dpadLeft = false, dpadRight = false;
    bool trigger = false;     // dominant-hand trigger with hysteresis
    float leftX = 0, leftY = 0; // SDL convention: +Y is down
    bool aimValid = false;
    Ray aim{};                // dominant-hand aim/pose ray in play space
    bool active = false;      // actions are live (session focused)
};

struct FrameTiming {
    int64_t predictedDisplayTime = 0;   // XrTime, ns
    int64_t predictedDisplayPeriod = 0; // ns
    double displaySeconds = 0;          // predictedDisplayTime in seconds
    bool shouldRender = false;
};

class Host {
  public:
    // Needs the window's GL context current (desktop GL 4.3+, GLX). eyeHeight
    // puts the starting head that high in play space (the renderer's design eye).
    static std::unique_ptr<Host> create(SDL_Window *window, float eyeHeight, std::string &error);
    virtual ~Host() = default;

    // Drains runtime events and drives the session state machine.
    virtual void pollEvents() = 0;
    // True from READY until the session stops; call frame() then.
    virtual bool sessionRunning() const = 0;
    // FOCUSED: the game may run and take input. Otherwise freeze it.
    virtual bool focused() const = 0;
    virtual bool exitRequested() const = 0;
    virtual void requestExit() = 0;

    // One XR frame: xrWaitFrame (the pacing point), xrBeginFrame, action sync,
    // then, when the runtime wants pixels, renderEye per eye and xrEndFrame with
    // one projection layer. Returns false if the frame could not be submitted.
    // prepare(timing) and the renderer's prepareFrame build the content: by
    // default for the next frame, while the GPU draws this one (so the CPU and
    // GPU overlap; a frame with nothing prepared builds its own first).
    // GRPP_VR_PREPARE_AHEAD=0 builds each frame's content in that frame.
    // pointer(timing) runs every frame with this frame's aim, before the eyes.
    virtual bool frame(EyeRenderer &renderer, const std::function<void(const FrameTiming &)> &prepare,
                       const std::function<void(const FrameTiming &)> &pointer) = 0;

    virtual const PadState &pad() const = 0;
    // Re-anchor the play space on the head's current yaw and position.
    virtual void recentre() = 0;
    virtual void haptic(float amplitude, float seconds) = 0;
    // Diagnostic runs render in standby and keep the game running.
    virtual bool forcedRender() const = 0;
};

} // namespace grpp::vr
