// OpenXR host for the Steam Frame: GL through Zink with the Xlib/GLX binding.
// Runtime facts this follows (steam-frame-porting playbook): request only the
// extensions used, size eyes from an absolute target, always submit a
// projection layer, flush each finished eye and wait once before releasing,
// treat SYNCHRONIZED + shouldRender=false as standby, never change the refresh
// rate mid-session.
#include "xr/xr_host.hpp"

#include <glad/gl.h>
// glad has already defined the GL types and __gl_h_, so glx.h only adds GLX.
#include <GL/glx.h>
#undef None
#undef Bool
#undef True
#undef False
#undef Status
#undef Always

#define XR_USE_PLATFORM_XLIB
#define XR_USE_GRAPHICS_API_OPENGL
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <SDL3/SDL.h>
#include <sfvr/sfvr_perf.h>
#include <sfvr/sfvr_view.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <vector>

namespace grpp::vr {
namespace {

constexpr const char *FrameControllerExtension = "XR_VALVE_frame_controller_interaction";
constexpr int64_t GL_SRGB8_ALPHA8_FORMAT = 0x8C43;
constexpr int64_t GL_RGBA8_FORMAT = 0x8058;

const char *envOr(const char *name, const char *fallback) {
    const char *value = std::getenv(name);
    return value && *value ? value : fallback;
}

double monotonicSeconds(clockid_t clock) {
    timespec t{};
    clock_gettime(clock, &t);
    return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
}

std::string resultName(XrInstance instance, XrResult result) {
    char name[XR_MAX_RESULT_STRING_SIZE] = {};
    if (instance == XR_NULL_HANDLE || XR_FAILED(xrResultToString(instance, result, name)))
        std::snprintf(name, sizeof name, "XrResult %d", int(result));
    return name;
}

// Column-major 4x4 helpers.
void quatToMatrix(const XrQuaternionf &q, float m[16]) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0] = 1 - 2 * (y * y + z * z);
    m[1] = 2 * (x * y + z * w);
    m[2] = 2 * (x * z - y * w);
    m[3] = 0;
    m[4] = 2 * (x * y - z * w);
    m[5] = 1 - 2 * (x * x + z * z);
    m[6] = 2 * (y * z + x * w);
    m[7] = 0;
    m[8] = 2 * (x * z + y * w);
    m[9] = 2 * (y * z - x * w);
    m[10] = 1 - 2 * (x * x + y * y);
    m[11] = 0;
    m[12] = m[13] = m[14] = 0;
    m[15] = 1;
}

// Inverse of a rigid pose: stage to eye.
void viewMatrix(const XrPosef &pose, float m[16]) {
    float r[16];
    quatToMatrix(pose.orientation, r);
    // Transpose the rotation, then translate by -R^T p.
    for (int c = 0; c < 3; ++c)
        for (int row = 0; row < 3; ++row)
            m[c * 4 + row] = r[row * 4 + c];
    m[3] = m[7] = m[11] = 0;
    const float px = pose.position.x, py = pose.position.y, pz = pose.position.z;
    m[12] = -(m[0] * px + m[4] * py + m[8] * pz);
    m[13] = -(m[1] * px + m[5] * py + m[9] * pz);
    m[14] = -(m[2] * px + m[6] * py + m[10] * pz);
    m[15] = 1;
}

void projectionMatrix(const XrFovf &fov, float nearZ, float farZ, float m[16]) {
    const float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
    const float u = std::tan(fov.angleUp), d = std::tan(fov.angleDown);
    const float w = r - l, h = u - d;
    std::fill(m, m + 16, 0.f);
    m[0] = 2 / w;
    m[5] = 2 / h;
    m[8] = (r + l) / w;
    m[9] = (u + d) / h;
    m[10] = -(farZ + nearZ) / (farZ - nearZ);
    m[11] = -1;
    m[14] = -2 * farZ * nearZ / (farZ - nearZ);
}

void rotate(const XrQuaternionf &q, const float v[3], float out[3]) {
    float m[16];
    quatToMatrix(q, m);
    for (int i = 0; i < 3; ++i)
        out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2];
}

struct EyeSwapchain {
    XrSwapchain handle = XR_NULL_HANDLE;
    int width = 0, height = 0;
    std::vector<XrSwapchainImageOpenGLKHR> images;
    std::vector<GLuint> framebuffers;
    GLuint depth = 0;
};

struct GpuTimer {
    std::array<GLuint, 12> queries{}; // begin, after eye 0, after eye 1; four frames deep
    std::array<bool, 4> pending{};
    // GPU clock (GL_TIMESTAMP) on the CPU side: just after eye 0 is flushed and
    // just after the final wait, for the start lag and the tail of each frame.
    std::array<GLint64, 4> flushed{}, waited{};
    int slot = 0;
    bool available = false;
};

class OpenXrHost final : public Host {
  public:
    ~OpenXrHost() override { shutdown(); }

    bool init(SDL_Window *window, float eyeHeight, std::string &error);
    void pollEvents() override;
    bool sessionRunning() const override { return running_; }
    bool focused() const override { return state_ == XR_SESSION_STATE_FOCUSED; }
    bool exitRequested() const override { return exit_; }
    void requestExit() override;
    bool frame(EyeRenderer &renderer, const std::function<void(const FrameTiming &)> &prepare,
               const std::function<void(const FrameTiming &)> &pointer) override;
    const PadState &pad() const override { return pad_; }
    void recentre() override { recentrePending_ = true; }
    void haptic(float amplitude, float seconds) override;
    bool forcedRender() const override { return forceRender_; }

  private:
    bool check(XrResult result, const char *what);
    bool createInstance(std::string &error);
    bool createSession(std::string &error);
    bool createSwapchains(std::string &error);
    bool createActions();
    bool suggest(const char *profile, const std::vector<std::pair<XrAction, const char *>> &bindings);
    void syncActions(XrTime time);
    void applyRecentre(XrTime time);
    void dumpEye(int eye, const EyeSwapchain &chain, GLuint framebuffer);
    void shutdown();
    XrPath path(const char *text);

    XrInstance instance_ = XR_NULL_HANDLE;
    XrSystemId system_ = XR_NULL_SYSTEM_ID;
    XrSession session_ = XR_NULL_HANDLE;
    XrSpace play_ = XR_NULL_HANDLE, view_ = XR_NULL_HANDLE;
    XrSpace aimSpace_[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    XrSessionState state_ = XR_SESSION_STATE_UNKNOWN;
    bool running_ = false, exit_ = false;
    bool hasFrameProfile_ = false, hasRefresh_ = false;
    std::array<EyeSwapchain, 2> eyes_{};
    int64_t format_ = 0;
    XrEnvironmentBlendMode blend_ = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    PFN_xrGetOpenGLGraphicsRequirementsKHR getGlRequirements_ = nullptr;
    PFN_xrEnumerateDisplayRefreshRatesFB enumerateRefresh_ = nullptr;
    PFN_xrGetDisplayRefreshRateFB getRefresh_ = nullptr;

    XrActionSet actionSet_ = XR_NULL_HANDLE;
    XrAction aim_ = XR_NULL_HANDLE, trigger_ = XR_NULL_HANDLE, move_ = XR_NULL_HANDLE;
    XrAction a_ = XR_NULL_HANDLE, b_ = XR_NULL_HANDLE, x_ = XR_NULL_HANDLE, y_ = XR_NULL_HANDLE;
    XrAction menu_ = XR_NULL_HANDLE, viewButton_ = XR_NULL_HANDLE, haptic_ = XR_NULL_HANDLE;
    std::array<XrAction, 4> dpad_{};
    XrPath hand_[2] = {XR_NULL_PATH, XR_NULL_PATH};
    bool actionsAttached_ = false, profileLogged_ = false;
    PadState pad_{};
    bool triggerHeld_ = false;

    sfvr_perf perf_{};
    double lastFrameEnd_ = 0;
    double lastThreadCpu_ = 0;
    int64_t lastDisplayTime_ = 0;
    uint64_t frames_ = 0;
    bool fovLogged_ = false, fovFallback_ = false;
    bool recentrePending_ = false;
    GpuTimer gpu_{};
    float lastGpuMs_ = -1;
    float lastGpuEyeMs_[2] = {-1, -1};
    double gpuEyeSum_[2] = {0, 0};
    unsigned long gpuEyeFrames_ = 0;
    // The render stage split, window sums: content (prepare), renderer build,
    // eye issue; and the GPU's start lag and tail around the final wait.
    double splitSum_[3] = {0, 0, 0};
    unsigned long splitFrames_ = 0;
    double lagSum_ = 0, tailSum_ = 0;
    unsigned long lagFrames_ = 0;
    bool prepareAhead_ = true, prepared_ = false;
    float eyeHeight_ = 1.2f;
    std::string dumpDir_;
    uint64_t dumpFrame_ = 0;
    bool dumped_ = false;
    bool forceRender_ = false;
};

XrPath OpenXrHost::path(const char *text) {
    XrPath result = XR_NULL_PATH;
    if (XR_FAILED(xrStringToPath(instance_, text, &result)))
        SDL_Log("[openxr] bad path %s", text);
    return result;
}

bool OpenXrHost::check(XrResult result, const char *what) {
    if (XR_SUCCEEDED(result))
        return true;
    SDL_Log("[openxr] %s failed: %s", what, resultName(instance_, result).c_str());
    return false;
}

bool OpenXrHost::createInstance(std::string &error) {
    uint32_t count = 0;
    xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr);
    std::vector<XrExtensionProperties> available(count, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, count, &count, available.data());
    auto offered = [&](const char *name) {
        return std::any_of(available.begin(), available.end(), [&](const XrExtensionProperties &e) {
            return std::strcmp(e.extensionName, name) == 0;
        });
    };
    if (!offered(XR_KHR_OPENGL_ENABLE_EXTENSION_NAME)) {
        error = "the OpenXR runtime has no XR_KHR_opengl_enable";
        return false;
    }
    std::vector<const char *> enabled{XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
    hasFrameProfile_ = offered(FrameControllerExtension);
    hasRefresh_ = offered(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    if (hasFrameProfile_)
        enabled.push_back(FrameControllerExtension);
    if (hasRefresh_)
        enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    std::string list;
    for (const char *name : enabled)
        list += std::string(list.empty() ? "" : " ") + name;
    SDL_Log("[openxr] %u extensions offered; enabling: %s", count, list.c_str());

    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
    std::snprintf(info.applicationInfo.applicationName, XR_MAX_APPLICATION_NAME_SIZE, "%s",
                  "Gridrunner++ Enhanced VR");
    info.applicationInfo.applicationVersion = 1;
    std::snprintf(info.applicationInfo.engineName, XR_MAX_ENGINE_NAME_SIZE, "%s", "grpp");
    info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    info.enabledExtensionCount = uint32_t(enabled.size());
    info.enabledExtensionNames = enabled.data();
    if (const XrResult r = xrCreateInstance(&info, &instance_); XR_FAILED(r)) {
        error = "xrCreateInstance: " + resultName(XR_NULL_HANDLE, r);
        return false;
    }
    XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
    xrGetInstanceProperties(instance_, &props);
    SDL_Log("[openxr] runtime %s %u.%u.%u", props.runtimeName,
            unsigned(XR_VERSION_MAJOR(props.runtimeVersion)),
            unsigned(XR_VERSION_MINOR(props.runtimeVersion)),
            unsigned(XR_VERSION_PATCH(props.runtimeVersion)));
    XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
    systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (const XrResult r = xrGetSystem(instance_, &systemInfo, &system_); XR_FAILED(r)) {
        error = "xrGetSystem: " + resultName(instance_, r);
        return false;
    }
    XrSystemProperties system{XR_TYPE_SYSTEM_PROPERTIES};
    xrGetSystemProperties(instance_, system_, &system);
    SDL_Log("[openxr] system %s, max swapchain %ux%u", system.systemName,
            system.graphicsProperties.maxSwapchainImageWidth,
            system.graphicsProperties.maxSwapchainImageHeight);
    xrGetInstanceProcAddr(instance_, "xrGetOpenGLGraphicsRequirementsKHR",
                          reinterpret_cast<PFN_xrVoidFunction *>(&getGlRequirements_));
    if (hasRefresh_) {
        xrGetInstanceProcAddr(instance_, "xrEnumerateDisplayRefreshRatesFB",
                              reinterpret_cast<PFN_xrVoidFunction *>(&enumerateRefresh_));
        xrGetInstanceProcAddr(instance_, "xrGetDisplayRefreshRateFB",
                              reinterpret_cast<PFN_xrVoidFunction *>(&getRefresh_));
    }
    return true;
}

bool OpenXrHost::createSession(std::string &error) {
    XrGraphicsRequirementsOpenGLKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
    if (!getGlRequirements_ || XR_FAILED(getGlRequirements_(instance_, system_, &requirements))) {
        error = "xrGetOpenGLGraphicsRequirementsKHR failed";
        return false;
    }
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    SDL_Log("[openxr] GL %s (%s); runtime wants GL %u.%u to %u.%u", glGetString(GL_VERSION),
            glGetString(GL_RENDERER), unsigned(XR_VERSION_MAJOR(requirements.minApiVersionSupported)),
            unsigned(XR_VERSION_MINOR(requirements.minApiVersionSupported)),
            unsigned(XR_VERSION_MAJOR(requirements.maxApiVersionSupported)),
            unsigned(XR_VERSION_MINOR(requirements.maxApiVersionSupported)));
    if (XR_MAKE_VERSION(major, minor, 0) < requirements.minApiVersionSupported) {
        error = "the GL context is older than the runtime accepts";
        return false;
    }

    // GLX entry points through SDL's loaded libGL, so the binary needs no libGL link.
    auto glx = [](const char *name) { return SDL_GL_GetProcAddress(name); };
    auto getDisplay = reinterpret_cast<Display *(*)()>(glx("glXGetCurrentDisplay"));
    auto getDrawable = reinterpret_cast<GLXDrawable (*)()>(glx("glXGetCurrentDrawable"));
    auto getContext = reinterpret_cast<GLXContext (*)()>(glx("glXGetCurrentContext"));
    auto queryDrawable =
        reinterpret_cast<void (*)(Display *, GLXDrawable, int, unsigned *)>(glx("glXQueryDrawable"));
    auto queryContext =
        reinterpret_cast<int (*)(Display *, GLXContext, int, int *)>(glx("glXQueryContext"));
    auto chooseConfig = reinterpret_cast<GLXFBConfig *(*)(Display *, int, const int *, int *)>(
        glx("glXChooseFBConfig"));
    auto configAttrib = reinterpret_cast<int (*)(Display *, GLXFBConfig, int, int *)>(
        glx("glXGetFBConfigAttrib"));
    if (!getDisplay || !getDrawable || !getContext || !queryDrawable || !queryContext ||
        !chooseConfig || !configAttrib) {
        error = "GLX entry points are missing; the VR build needs SDL's x11 video driver";
        return false;
    }
    XrGraphicsBindingOpenGLXlibKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR};
    binding.xDisplay = getDisplay();
    binding.glxDrawable = getDrawable();
    binding.glxContext = getContext();
    if (!binding.xDisplay || !binding.glxContext) {
        error = "no current GLX context";
        return false;
    }
    // Zink's glXQueryContext(GLX_FBCONFIG_ID) can return -1; the drawable's id is real.
    unsigned drawableConfig = 0;
    queryDrawable(binding.xDisplay, binding.glxDrawable, GLX_FBCONFIG_ID, &drawableConfig);
    int contextConfig = 0, screen = 0;
    queryContext(binding.xDisplay, binding.glxContext, GLX_FBCONFIG_ID, &contextConfig);
    queryContext(binding.xDisplay, binding.glxContext, GLX_SCREEN, &screen);
    const int configId = drawableConfig ? int(drawableConfig) : contextConfig;
    const int attributes[] = {GLX_FBCONFIG_ID, configId, 0};
    int matches = 0;
    GLXFBConfig *configs = chooseConfig(binding.xDisplay, screen, attributes, &matches);
    if (configs && matches > 0) {
        binding.glxFBConfig = configs[0];
        int visual = 0;
        configAttrib(binding.xDisplay, configs[0], GLX_VISUAL_ID, &visual);
        binding.visualid = uint32_t(visual);
    }
    SDL_Log("[openxr] binding: OpenGL Xlib/GLX, fbconfig %d (drawable %u, context %d, %d "
            "match), visual 0x%x, screen %d",
            configId, drawableConfig, contextConfig, matches, binding.visualid, screen);
    // configs is left to Xlib (one small array, once per run).

    XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO};
    info.next = &binding;
    info.systemId = system_;
    if (const XrResult r = xrCreateSession(instance_, &info, &session_); XR_FAILED(r)) {
        error = "xrCreateSession: " + resultName(instance_, r);
        return false;
    }

    XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space.poseInReferenceSpace.orientation.w = 1;
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    // Play space: LOCAL with its origin eyeHeight_ below the starting head, so
    // the head sits at the diorama's design eye height, seated or standing.
    space.poseInReferenceSpace.position.y = -eyeHeight_;
    if (!check(xrCreateReferenceSpace(session_, &space, &play_), "LOCAL space"))
        return error = "no LOCAL space", false;
    space.poseInReferenceSpace.position.y = 0;
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    check(xrCreateReferenceSpace(session_, &space, &view_), "VIEW space");

    uint32_t count = 0;
    xrEnumerateEnvironmentBlendModes(instance_, system_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     0, &count, nullptr);
    std::vector<XrEnvironmentBlendMode> modes(count);
    xrEnumerateEnvironmentBlendModes(instance_, system_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                     count, &count, modes.data());
    std::string list;
    for (auto mode : modes)
        list += " " + std::to_string(int(mode));
    blend_ = modes.empty() ? XR_ENVIRONMENT_BLEND_MODE_OPAQUE : modes.front();
    if (std::find(modes.begin(), modes.end(), XR_ENVIRONMENT_BLEND_MODE_OPAQUE) != modes.end())
        blend_ = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    SDL_Log("[openxr] blend modes:%s; using %d", list.c_str(), int(blend_));

    if (hasRefresh_ && enumerateRefresh_ && getRefresh_) {
        uint32_t rates = 0;
        enumerateRefresh_(session_, 0, &rates, nullptr);
        std::vector<float> offered(rates);
        enumerateRefresh_(session_, rates, &rates, offered.data());
        float current = 0;
        getRefresh_(session_, &current);
        std::string text;
        for (float rate : offered)
            text += " " + std::to_string(int(std::lround(rate)));
        // The per-app SteamVR rate is set before launch; never requested here.
        SDL_Log("[openxr] refresh offered:%s Hz; current %.1f Hz", text.c_str(), current);
    }
    return true;
}

bool OpenXrHost::createSwapchains(std::string &error) {
    uint32_t count = 0;
    xrEnumerateSwapchainFormats(session_, 0, &count, nullptr);
    std::vector<int64_t> formats(count);
    xrEnumerateSwapchainFormats(session_, count, &count, formats.data());
    std::string list;
    for (int64_t format : formats) {
        char hex[16];
        std::snprintf(hex, sizeof hex, " 0x%llx", static_cast<unsigned long long>(format));
        list += hex;
    }
    // The game's pictures are already gamma-encoded. Into an sRGB image they go
    // with GL_FRAMEBUFFER_SRGB off, so the encoding happens exactly once.
    for (int64_t want : {GL_SRGB8_ALPHA8_FORMAT, GL_RGBA8_FORMAT})
        if (std::find(formats.begin(), formats.end(), want) != formats.end()) {
            format_ = want;
            break;
        }
    if (!format_) {
        error = "no RGBA8 or SRGB8_ALPHA8 swapchain format";
        return false;
    }
    SDL_Log("[openxr] swapchain formats:%s; using 0x%llx (%s, framebuffer sRGB off)", list.c_str(),
            static_cast<unsigned long long>(format_),
            format_ == GL_SRGB8_ALPHA8_FORMAT ? "GL_SRGB8_ALPHA8" : "GL_RGBA8");

    std::array<XrViewConfigurationView, 2> views{};
    views.fill({XR_TYPE_VIEW_CONFIGURATION_VIEW});
    count = 2;
    if (!check(xrEnumerateViewConfigurationViews(instance_, system_,
                                                 XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2,
                                                 &count, views.data()),
               "view configuration views"))
        return error = "no stereo views", false;
    // Absolute target, never a multiple of the recommendation (a per-app
    // resolution override would otherwise multiply twice).
    const int target = std::clamp(std::atoi(envOr("GRPP_VR_EYE", "2160")), 512, 4096);
    for (int eye = 0; eye < 2; ++eye) {
        auto &chain = eyes_[size_t(eye)];
        const auto &v = views[size_t(eye)];
        chain.width = std::min<int>(target, int(v.maxImageRectWidth));
        chain.height = std::min<int>(target, int(v.maxImageRectHeight));
        SDL_Log("[openxr] eye %d: recommended %ux%u, max %ux%u, using %dx%d", eye,
                v.recommendedImageRectWidth, v.recommendedImageRectHeight, v.maxImageRectWidth,
                v.maxImageRectHeight, chain.width, chain.height);
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        info.format = format_;
        info.sampleCount = 1;
        info.width = uint32_t(chain.width);
        info.height = uint32_t(chain.height);
        info.faceCount = 1;
        info.arraySize = 1;
        info.mipCount = 1;
        if (!check(xrCreateSwapchain(session_, &info, &chain.handle), "xrCreateSwapchain"))
            return error = "swapchain creation failed", false;
        uint32_t images = 0;
        xrEnumerateSwapchainImages(chain.handle, 0, &images, nullptr);
        chain.images.assign(images, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR});
        xrEnumerateSwapchainImages(chain.handle, images, &images,
                                   reinterpret_cast<XrSwapchainImageBaseHeader *>(chain.images.data()));
        glGenRenderbuffers(1, &chain.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, chain.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, chain.width, chain.height);
        chain.framebuffers.resize(images);
        glGenFramebuffers(GLsizei(images), chain.framebuffers.data());
        for (uint32_t i = 0; i < images; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, chain.framebuffers[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                   chain.images[i].image, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, chain.depth);
            const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (status != GL_FRAMEBUFFER_COMPLETE) {
                SDL_Log("[openxr] eye %d image %u framebuffer incomplete 0x%x", eye, i, status);
                error = "eye framebuffer incomplete";
                return false;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        SDL_Log("[openxr] eye %d swapchain: %u images, depth 24-bit renderbuffer", eye, images);
    }
    // GPU time per frame from timestamp queries read a few frames late.
    if (glGenQueries && glQueryCounter && glGetQueryObjectui64v) {
        glGenQueries(GLsizei(gpu_.queries.size()), gpu_.queries.data());
        gpu_.available = true;
    }
    return true;
}

bool OpenXrHost::suggest(const char *profile,
                         const std::vector<std::pair<XrAction, const char *>> &bindings) {
    std::vector<XrActionSuggestedBinding> list;
    for (const auto &[action, source] : bindings)
        list.push_back({action, path(source)});
    XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggested.interactionProfile = path(profile);
    suggested.suggestedBindings = list.data();
    suggested.countSuggestedBindings = uint32_t(list.size());
    const XrResult r = xrSuggestInteractionProfileBindings(instance_, &suggested);
    SDL_Log("[openxr] suggest %s (%zu bindings): %s", profile, list.size(),
            resultName(instance_, r).c_str());
    return XR_SUCCEEDED(r);
}

bool OpenXrHost::createActions() {
    XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::snprintf(setInfo.actionSetName, sizeof setInfo.actionSetName, "gameplay");
    std::snprintf(setInfo.localizedActionSetName, sizeof setInfo.localizedActionSetName, "Gameplay");
    if (!check(xrCreateActionSet(instance_, &setInfo, &actionSet_), "xrCreateActionSet"))
        return false;
    hand_[0] = path("/user/hand/left");
    hand_[1] = path("/user/hand/right");
    auto make = [&](XrAction &action, const char *name, const char *localized, XrActionType type,
                    bool bothHands) {
        XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
        info.actionType = type;
        std::snprintf(info.actionName, sizeof info.actionName, "%s", name);
        std::snprintf(info.localizedActionName, sizeof info.localizedActionName, "%s", localized);
        if (bothHands) {
            info.countSubactionPaths = 2;
            info.subactionPaths = hand_;
        }
        return check(xrCreateAction(actionSet_, &info, &action), name);
    };
    bool ok = make(aim_, "aim", "Aim", XR_ACTION_TYPE_POSE_INPUT, true) &&
              make(trigger_, "pointer", "Point and Click", XR_ACTION_TYPE_FLOAT_INPUT, false) &&
              make(move_, "move", "Move", XR_ACTION_TYPE_VECTOR2F_INPUT, false) &&
              make(a_, "confirm_bomb", "Confirm and Bomb", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(b_, "secondary_back", "Secondary Fire and Back", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(x_, "alternate", "Alternate Craft", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(y_, "north", "North Button", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(menu_, "pause", "Pause", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(viewButton_, "view", "Back and Recentre", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(dpad_[0], "dpad_up", "D-Pad Up", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(dpad_[1], "dpad_down", "D-Pad Down", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(dpad_[2], "dpad_left", "D-Pad Left", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(dpad_[3], "dpad_right", "D-Pad Right", XR_ACTION_TYPE_BOOLEAN_INPUT, false) &&
              make(haptic_, "haptic", "Haptics", XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
    if (!ok)
        return false;

    std::vector<std::pair<XrAction, const char *>> frame{
        {aim_, "/user/hand/left/input/aim/pose"},
        {aim_, "/user/hand/right/input/aim/pose"},
        {trigger_, "/user/hand/right/input/trigger/value"},
        {move_, "/user/hand/left/input/thumbstick"},
        {a_, "/user/hand/right/input/a/click"},
        {b_, "/user/hand/right/input/b/click"},
        {x_, "/user/hand/right/input/x/click"},
        {y_, "/user/hand/right/input/y/click"},
        {menu_, "/user/hand/right/input/menu/click"},
        {viewButton_, "/user/hand/left/input/view/click"},
        {haptic_, "/user/hand/left/output/haptic"},
        {haptic_, "/user/hand/right/output/haptic"},
    };
    auto withDpad = frame;
    withDpad.insert(withDpad.end(), {{dpad_[0], "/user/hand/left/input/dpad_up/click"},
                                     {dpad_[1], "/user/hand/left/input/dpad_down/click"},
                                     {dpad_[2], "/user/hand/left/input/dpad_left/click"},
                                     {dpad_[3], "/user/hand/left/input/dpad_right/click"}});
    if (hasFrameProfile_ && !suggest("/interaction_profiles/valve/frame_controller_valve", withDpad))
        suggest("/interaction_profiles/valve/frame_controller_valve", frame);
    suggest("/interaction_profiles/valve/index_controller",
            {{aim_, "/user/hand/left/input/aim/pose"},
             {aim_, "/user/hand/right/input/aim/pose"},
             {trigger_, "/user/hand/right/input/trigger/value"},
             {move_, "/user/hand/left/input/thumbstick"},
             {a_, "/user/hand/right/input/a/click"},
             {b_, "/user/hand/right/input/b/click"},
             {x_, "/user/hand/left/input/a/click"},
             {y_, "/user/hand/left/input/b/click"},
             {menu_, "/user/hand/right/input/thumbstick/click"},
             {viewButton_, "/user/hand/left/input/thumbstick/click"},
             {haptic_, "/user/hand/left/output/haptic"},
             {haptic_, "/user/hand/right/output/haptic"}});
    suggest("/interaction_profiles/oculus/touch_controller",
            {{aim_, "/user/hand/left/input/aim/pose"},
             {aim_, "/user/hand/right/input/aim/pose"},
             {trigger_, "/user/hand/right/input/trigger/value"},
             {move_, "/user/hand/left/input/thumbstick"},
             {a_, "/user/hand/right/input/a/click"},
             {b_, "/user/hand/right/input/b/click"},
             {x_, "/user/hand/left/input/x/click"},
             {y_, "/user/hand/left/input/y/click"},
             {menu_, "/user/hand/left/input/menu/click"},
             {viewButton_, "/user/hand/left/input/thumbstick/click"},
             {haptic_, "/user/hand/left/output/haptic"},
             {haptic_, "/user/hand/right/output/haptic"}});

    for (int hand = 0; hand < 2; ++hand) {
        XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        info.action = aim_;
        info.subactionPath = hand_[hand];
        info.poseInActionSpace.orientation.w = 1;
        check(xrCreateActionSpace(session_, &info, &aimSpace_[hand]), "aim space");
    }
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &actionSet_;
    actionsAttached_ = check(xrAttachSessionActionSets(session_, &attach), "attach action sets");
    SDL_Log("[openxr] controller actions %s", actionsAttached_ ? "attached" : "unavailable");
    return actionsAttached_;
}

bool OpenXrHost::init(SDL_Window *, float eyeHeight, std::string &error) {
    eyeHeight_ = std::clamp(eyeHeight, .3f, 2.5f);
    const char *names[] = {"wait", "app", "render", "finish", "thread"};
    sfvr_perf_init(&perf_, 10.0, names, 5);
    dumpDir_ = envOr("GRPP_VR_DUMP_DIR", "");
    dumpFrame_ = uint64_t(std::max(1, std::atoi(envOr("GRPP_VR_DUMP_FRAME", "240"))));
    // Unattended runs only (armed by a one-shot diag file): render in standby,
    // with a straight-ahead pose when the runtime locates none.
    forceRender_ = std::atoi(envOr("GRPP_VR_FORCE_RENDER", "0")) != 0;
    if (forceRender_)
        SDL_Log("[openxr] force render on (diagnostic run)");
    prepareAhead_ = std::atoi(envOr("GRPP_VR_PREPARE_AHEAD", "1")) != 0;
    SDL_Log("[openxr] content prepared %s", prepareAhead_ ? "a frame ahead, during the GPU wait"
                                                           : "in its own frame");
    if (!createInstance(error) || !createSession(error) || !createSwapchains(error))
        return false;
    if (!createActions())
        SDL_Log("[openxr] controller actions unavailable; the SDL gamepad stays the only input");
    return true;
}

void OpenXrHost::requestExit() {
    if (session_ != XR_NULL_HANDLE && running_)
        xrRequestExitSession(session_);
    else
        exit_ = true;
}

void OpenXrHost::pollEvents() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    while (instance_ != XR_NULL_HANDLE && xrPollEvent(instance_, &event) == XR_SUCCESS) {
        switch (event.type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
            const auto &changed = reinterpret_cast<const XrEventDataSessionStateChanged &>(event);
            state_ = changed.state;
            SDL_Log("[openxr] session state %d", int(state_));
            if (state_ == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                running_ = check(xrBeginSession(session_, &begin), "xrBeginSession");
                lastDisplayTime_ = 0;
            } else if (state_ == XR_SESSION_STATE_STOPPING) {
                check(xrEndSession(session_), "xrEndSession");
                running_ = false;
            } else if (state_ == XR_SESSION_STATE_EXITING ||
                       state_ == XR_SESSION_STATE_LOSS_PENDING) {
                running_ = false;
                exit_ = true;
            }
            if (state_ != XR_SESSION_STATE_FOCUSED) {
                pad_ = {};
                triggerHeld_ = false;
            }
            break;
        }
        case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
            exit_ = true;
            running_ = false;
            break;
        case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
            profileLogged_ = false;
            break;
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING:
            SDL_Log("[openxr] reference space change pending (system recentre)");
            break;
        default:
            break;
        }
        event = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

void OpenXrHost::syncActions(XrTime time) {
    if (!actionsAttached_ || state_ != XR_SESSION_STATE_FOCUSED) {
        pad_ = {};
        triggerHeld_ = false;
        return;
    }
    XrActiveActionSet active{actionSet_, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    if (XR_FAILED(xrSyncActions(session_, &sync)))
        return;
    auto boolean = [&](XrAction action) {
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action = action;
        XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
        return XR_SUCCEEDED(xrGetActionStateBoolean(session_, &info, &state)) && state.isActive &&
               state.currentState;
    };
    PadState next;
    next.active = true;
    next.south = boolean(a_);
    next.east = boolean(b_);
    next.west = boolean(x_);
    next.north = boolean(y_);
    next.start = boolean(menu_);
    next.view = boolean(viewButton_);
    next.dpadUp = boolean(dpad_[0]);
    next.dpadDown = boolean(dpad_[1]);
    next.dpadLeft = boolean(dpad_[2]);
    next.dpadRight = boolean(dpad_[3]);
    {
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action = move_;
        XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(xrGetActionStateVector2f(session_, &info, &stick)) && stick.isActive) {
            next.leftX = std::clamp(stick.currentState.x, -1.f, 1.f);
            next.leftY = std::clamp(-stick.currentState.y, -1.f, 1.f);
        }
        info.action = trigger_;
        XrActionStateFloat value{XR_TYPE_ACTION_STATE_FLOAT};
        if (XR_SUCCEEDED(xrGetActionStateFloat(session_, &info, &value)) && value.isActive)
            triggerHeld_ = triggerHeld_ ? value.currentState > .45f : value.currentState > .6f;
        else
            triggerHeld_ = false;
        next.trigger = triggerHeld_;
    }
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    if (aimSpace_[1] != XR_NULL_HANDLE &&
        XR_SUCCEEDED(xrLocateSpace(aimSpace_[1], play_, time, &location)) &&
        (location.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
        (location.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        const float forward[3] = {0, 0, -1};
        next.aim.origin[0] = location.pose.position.x;
        next.aim.origin[1] = location.pose.position.y;
        next.aim.origin[2] = location.pose.position.z;
        rotate(location.pose.orientation, forward, next.aim.direction);
        next.aimValid = true;
    }
    pad_ = next;
    if (!profileLogged_) {
        for (int hand = 0; hand < 2; ++hand) {
            XrInteractionProfileState profile{XR_TYPE_INTERACTION_PROFILE_STATE};
            if (XR_SUCCEEDED(xrGetCurrentInteractionProfile(session_, hand_[hand], &profile)) &&
                profile.interactionProfile != XR_NULL_PATH) {
                char text[XR_MAX_PATH_LENGTH] = {};
                uint32_t length = 0;
                xrPathToString(instance_, profile.interactionProfile, sizeof text, &length, text);
                SDL_Log("[openxr] active profile %s: %s", hand ? "right" : "left", text);
                profileLogged_ = true;
            }
        }
        if (profileLogged_) {
            // The bound sources for each action, for the input record.
            for (auto [action, name] :
                 std::initializer_list<std::pair<XrAction, const char *>>{
                     {aim_, "aim"}, {trigger_, "pointer"}, {move_, "move"}, {a_, "confirm_bomb"},
                     {b_, "secondary_back"}, {x_, "alternate"}, {menu_, "pause"},
                     {viewButton_, "view"}, {dpad_[0], "dpad_up"}, {dpad_[3], "dpad_right"}}) {
                XrBoundSourcesForActionEnumerateInfo info{
                    XR_TYPE_BOUND_SOURCES_FOR_ACTION_ENUMERATE_INFO};
                info.action = action;
                uint32_t count = 0;
                xrEnumerateBoundSourcesForAction(session_, &info, 0, &count, nullptr);
                std::vector<XrPath> sources(count);
                xrEnumerateBoundSourcesForAction(session_, &info, count, &count, sources.data());
                std::string text;
                for (XrPath source : sources) {
                    char buffer[XR_MAX_PATH_LENGTH] = {};
                    uint32_t length = 0;
                    xrPathToString(instance_, source, sizeof buffer, &length, buffer);
                    text += std::string(" ") + buffer;
                }
                SDL_Log("[openxr] bound %s:%s", name, text.empty() ? " (none)" : text.c_str());
            }
        }
    }
}

void OpenXrHost::applyRecentre(XrTime time) {
    recentrePending_ = false;
    XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
    if (view_ == XR_NULL_HANDLE || XR_FAILED(xrLocateSpace(view_, play_, time, &head)) ||
        !(head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
        return;
    // Yaw only, from the head's forward vector, with the head's position as the new origin.
    const float forward[3] = {0, 0, -1};
    float f[3];
    rotate(head.pose.orientation, forward, f);
    const float yaw = std::atan2(-f[0], -f[2]);
    XrReferenceSpaceCreateInfo info{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    // The new space is expressed in the current play space, which may already be offset.
    XrSpace next = XR_NULL_HANDLE;
    XrSpaceLocation base{XR_TYPE_SPACE_LOCATION};
    XrSpace local = XR_NULL_HANDLE;
    XrReferenceSpaceCreateInfo plain{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    plain.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    plain.poseInReferenceSpace.orientation.w = 1;
    if (XR_FAILED(xrCreateReferenceSpace(session_, &plain, &local)))
        return;
    if (XR_SUCCEEDED(xrLocateSpace(view_, local, time, &base)) &&
        (base.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
        float bf[3];
        rotate(base.pose.orientation, forward, bf);
        const float baseYaw = std::atan2(-bf[0], -bf[2]);
        info.poseInReferenceSpace.orientation = {0, std::sin(baseYaw / 2), 0, std::cos(baseYaw / 2)};
        info.poseInReferenceSpace.position = base.pose.position;
        info.poseInReferenceSpace.position.y -= eyeHeight_;
        if (XR_SUCCEEDED(xrCreateReferenceSpace(session_, &info, &next))) {
            xrDestroySpace(play_);
            play_ = next;
            SDL_Log("[openxr] recentred (yaw %.1f deg in play space)", double(yaw * 57.29578f));
        }
    }
    xrDestroySpace(local);
}

void OpenXrHost::haptic(float amplitude, float seconds) {
    if (!actionsAttached_ || state_ != XR_SESSION_STATE_FOCUSED)
        return;
    for (int hand = 0; hand < 2; ++hand) {
        XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
        vibration.amplitude = amplitude;
        vibration.duration = XrDuration(seconds * 1e9);
        vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
        XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
        info.action = haptic_;
        info.subactionPath = hand_[hand];
        xrApplyHapticFeedback(session_, &info, reinterpret_cast<XrHapticBaseHeader *>(&vibration));
    }
}

void OpenXrHost::dumpEye(int eye, const EyeSwapchain &chain, GLuint framebuffer) {
    // Diagnostic only: a synchronous readback, once, never during a timing run.
    std::vector<unsigned char> pixels(size_t(chain.width) * size_t(chain.height) * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
    glReadPixels(0, 0, chain.width, chain.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    auto at = [&](int x, int y) {
        const auto *p = &pixels[(size_t(y) * size_t(chain.width) + size_t(x)) * 4];
        return std::array<int, 3>{p[0], p[1], p[2]};
    };
    const auto c = at(chain.width / 2, chain.height / 2), corner = at(chain.width / 8, chain.height * 7 / 8),
               other = at(chain.width * 7 / 8, chain.height * 7 / 8);
    SDL_Log("[vr-dump] eye %d %dx%d centre %d,%d,%d upper-left %d,%d,%d upper-right %d,%d,%d", eye,
            chain.width, chain.height, c[0], c[1], c[2], corner[0], corner[1], corner[2], other[0],
            other[1], other[2]);
    if (dumpDir_.empty())
        return;
    const std::string file = dumpDir_ + "/eye" + std::to_string(eye) + ".ppm";
    std::ofstream out(file, std::ios::binary);
    out << "P6\n" << chain.width << ' ' << chain.height << "\n255\n";
    for (int y = chain.height - 1; y >= 0; --y)
        for (int x = 0; x < chain.width; ++x) {
            const auto *p = &pixels[(size_t(y) * size_t(chain.width) + size_t(x)) * 4];
            out.write(reinterpret_cast<const char *>(p), 3);
        }
    SDL_Log("[vr-dump] wrote %s", file.c_str());
}

bool OpenXrHost::frame(EyeRenderer &renderer, const std::function<void(const FrameTiming &)> &prepare,
                       const std::function<void(const FrameTiming &)> &pointer) {
    if (!running_)
        return false;
    const double start = monotonicSeconds(CLOCK_MONOTONIC);
    const double appMs = lastFrameEnd_ > 0 ? (start - lastFrameEnd_) * 1e3 : 0;
    XrFrameState state{XR_TYPE_FRAME_STATE};
    if (!check(xrWaitFrame(session_, nullptr, &state), "xrWaitFrame"))
        return false;
    const double waited = monotonicSeconds(CLOCK_MONOTONIC);
    if (!check(xrBeginFrame(session_, nullptr), "xrBeginFrame"))
        return false;
    int missed = 0;
    if (lastDisplayTime_ && state.predictedDisplayPeriod > 0) {
        const double steps = double(state.predictedDisplayTime - lastDisplayTime_) /
                             double(state.predictedDisplayPeriod);
        missed = std::max(0, int(std::lround(steps)) - 1);
    }
    lastDisplayTime_ = state.predictedDisplayTime;
    if (recentrePending_)
        applyRecentre(state.predictedDisplayTime);
    syncActions(state.predictedDisplayTime);

    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    std::array<XrCompositionLayerProjectionView, 2> projected{};
    std::array<XrView, 2> views{};
    views.fill({XR_TYPE_VIEW});
    bool submitted = false;
    float eyeMs[2] = {0, 0};
    double renderMs = 0, finishMs = 0;
    const bool render = state.shouldRender || forceRender_;
    if (render) {
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime = state.predictedDisplayTime;
        locate.space = play_;
        XrViewState viewState{XR_TYPE_VIEW_STATE};
        uint32_t count = 2;
        bool located =
            XR_SUCCEEDED(xrLocateViews(session_, &locate, &viewState, 2, &count, views.data())) &&
            count == 2 && (viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT);
        // Standby gives the couch pose; a forced render uses a fixed straight-ahead one.
        if (forceRender_ && (!located || !state.shouldRender)) {
            for (int eye = 0; eye < 2; ++eye) {
                views[size_t(eye)].pose = {{0, 0, 0, 1}, {eye ? .0345f : -.0345f, eyeHeight_, 0}};
                views[size_t(eye)].fov = eye == 0 ? XrFovf{-1.028f, 0.885f, 0.864f, -1.048f}
                                                  : XrFovf{-0.885f, 1.028f, 0.864f, -1.048f};
            }
            located = true;
        }
        if (located) {
            if (!fovLogged_) {
                fovLogged_ = true;
                for (int eye = 0; eye < 2; ++eye) {
                    const auto &f = views[size_t(eye)].fov;
                    const auto &p = views[size_t(eye)].pose.position;
                    const auto &q = views[size_t(eye)].pose.orientation;
                    SDL_Log("[openxr] eye %d fov L %.3f R %.3f U %.3f D %.3f rad, at %.4f %.4f %.4f, "
                            "orientation %.3f %.3f %.3f %.3f%s",
                            eye, f.angleLeft, f.angleRight, f.angleUp, f.angleDown, p.x, p.y, p.z,
                            q.x, q.y, q.z, q.w, state.shouldRender ? "" : " (forced)");
                    // An inverted or narrow FOV was seen once on a GL compat context;
                    // fall back to the measured Frame FOV if it happens here.
                    if (f.angleLeft >= 0 || f.angleRight <= 0 || f.angleUp <= 0 || f.angleDown >= 0 ||
                        f.angleRight - f.angleLeft < 1.2f)
                        fovFallback_ = true;
                }
                if (fovFallback_)
                    SDL_Log("[openxr] located FOV looks wrong; using the measured Frame FOV");
            }
            const FrameTiming timing{state.predictedDisplayTime, state.predictedDisplayPeriod,
                                     double(state.predictedDisplayTime) * 1e-9, true};
            const double renderStart = monotonicSeconds(CLOCK_MONOTONIC);
            double contentMs = 0, buildMs = 0;
            // Content for this frame: built during the last frame's GPU wait, or
            // now when nothing was (the first frame, or after frames without pixels).
            auto build = [&]() {
                const double a = monotonicSeconds(CLOCK_MONOTONIC);
                if (prepare)
                    prepare(timing);
                const double b = monotonicSeconds(CLOCK_MONOTONIC);
                renderer.prepareFrame(timing.displaySeconds);
                contentMs += (b - a) * 1e3;
                buildMs += (monotonicSeconds(CLOCK_MONOTONIC) - b) * 1e3;
            };
            if (!prepareAhead_ || !prepared_)
                build();
            prepared_ = false;
            // The pointer always follows this frame's aim.
            if (pointer)
                pointer(timing);
            renderer.refreshPointer();
            const double issueStart = monotonicSeconds(CLOCK_MONOTONIC);
            if (gpu_.available) {
                const size_t s = size_t(gpu_.slot);
                if (gpu_.pending[s]) {
                    // Read four frames late, so this never waits on the GPU.
                    GLuint64 t[3] = {};
                    for (int i = 0; i < 3; ++i)
                        glGetQueryObjectui64v(gpu_.queries[s * 3 + size_t(i)], GL_QUERY_RESULT, &t[i]);
                    lastGpuMs_ = float(double(t[2] - t[0]) * 1e-6);
                    lastGpuEyeMs_[0] = float(double(t[1] - t[0]) * 1e-6);
                    lastGpuEyeMs_[1] = float(double(t[2] - t[1]) * 1e-6);
                    gpuEyeSum_[0] += lastGpuEyeMs_[0];
                    gpuEyeSum_[1] += lastGpuEyeMs_[1];
                    ++gpuEyeFrames_;
                    if (gpu_.flushed[s] > 0 && gpu_.waited[s] > 0) {
                        lagSum_ += double(int64_t(t[0]) - gpu_.flushed[s]) * 1e-6;
                        tailSum_ += double(gpu_.waited[s] - int64_t(t[2])) * 1e-6;
                        ++lagFrames_;
                    }
                }
                gpu_.flushed[s] = gpu_.waited[s] = 0;
                glQueryCounter(gpu_.queries[s * 3], GL_TIMESTAMP);
            }
            std::array<uint32_t, 2> index{};
            for (int eye = 0; eye < 2; ++eye) {
                const double eyeStart = monotonicSeconds(CLOCK_MONOTONIC);
                auto &chain = eyes_[size_t(eye)];
                XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                xrAcquireSwapchainImage(chain.handle, &acquire, &index[size_t(eye)]);
                XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wait.timeout = XR_INFINITE_DURATION;
                xrWaitSwapchainImage(chain.handle, &wait);
                XrView view = views[size_t(eye)];
                if (fovFallback_)
                    view.fov = eye == 0 ? XrFovf{-1.028f, 0.885f, 0.864f, -1.048f}
                                        : XrFovf{-0.885f, 1.028f, 0.864f, -1.048f};
                EyeView eyeView{};
                viewMatrix(view.pose, eyeView.view);
                projectionMatrix(view.fov, 0.05f, 100.f, eyeView.projection);
                eyeView.eyePosition[0] = view.pose.position.x;
                eyeView.eyePosition[1] = view.pose.position.y;
                eyeView.eyePosition[2] = view.pose.position.z;
                eyeView.framebuffer = chain.framebuffers[index[size_t(eye)]];
                eyeView.width = chain.width;
                eyeView.height = chain.height;
                glBindFramebuffer(GL_FRAMEBUFFER, eyeView.framebuffer);
                glViewport(0, 0, chain.width, chain.height);
                glDisable(GL_FRAMEBUFFER_SRGB);
                renderer.renderEye(eye, eyeView);
                if (frames_ == 0) {
                    const GLenum glError = glGetError();
                    SDL_Log("[openxr] eye %d first render: GL error 0x%x", eye, glError);
                }
                if (!dumped_ && frames_ + 1 >= dumpFrame_)
                    dumpEye(eye, chain, eyeView.framebuffer);
                if (gpu_.available)
                    glQueryCounter(gpu_.queries[size_t(gpu_.slot) * 3 + 1 + size_t(eye)], GL_TIMESTAMP);
                // Zink: flush each finished eye so the GPU starts on it now.
                glFlush();
                if (gpu_.available && eye == 0)
                    glGetInteger64v(GL_TIMESTAMP, &gpu_.flushed[size_t(gpu_.slot)]);
                auto &p = projected[size_t(eye)];
                p = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
                p.pose = view.pose;
                p.fov = view.fov;
                p.subImage.swapchain = chain.handle;
                p.subImage.imageRect = {{0, 0}, {chain.width, chain.height}};
                eyeMs[eye] = float((monotonicSeconds(CLOCK_MONOTONIC) - eyeStart) * 1e3);
            }
            if (!dumped_ && frames_ + 1 >= dumpFrame_)
                dumped_ = true;
            const size_t timedSlot = size_t(gpu_.slot);
            if (gpu_.available) {
                gpu_.pending[timedSlot] = true;
                gpu_.slot = (gpu_.slot + 1) % int(gpu_.pending.size());
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            const double issueMs = (monotonicSeconds(CLOCK_MONOTONIC) - issueStart) * 1e3;
            // Both eyes are flushed and the GPU is on them: build the next frame's
            // content now instead of waiting idle. It reads only the game's
            // presentation state (never advances it), and its uploads orphan the
            // buffers this frame's draws still read.
            if (prepareAhead_) {
                build();
                prepared_ = true;
            }
            const double finishStart = monotonicSeconds(CLOCK_MONOTONIC);
            renderMs = (finishStart - renderStart) * 1e3;
            splitSum_[0] += contentMs;
            splitSum_[1] += buildMs;
            splitSum_[2] += issueMs;
            ++splitFrames_;
            // SteamVR's GL path through Zink doesn't wait for the image's work
            // itself: wait once, then release both eyes.
            glFinish();
            finishMs = (monotonicSeconds(CLOCK_MONOTONIC) - finishStart) * 1e3;
            if (gpu_.available)
                glGetInteger64v(GL_TIMESTAMP, &gpu_.waited[timedSlot]);
            for (auto &chain : eyes_) {
                XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                xrReleaseSwapchainImage(chain.handle, &release);
            }
            layer.space = play_;
            layer.viewCount = 2;
            layer.views = projected.data();
            submitted = true;
        }
    }
    const XrCompositionLayerBaseHeader *layers[] = {
        reinterpret_cast<const XrCompositionLayerBaseHeader *>(&layer)};
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = state.predictedDisplayTime;
    end.environmentBlendMode = blend_;
    end.layerCount = submitted ? 1 : 0;
    end.layers = submitted ? layers : nullptr;
    const bool ended = check(xrEndFrame(session_, &end), "xrEndFrame");
    // Content prepared ahead belongs to the very next frame only.
    if (!submitted)
        prepared_ = false;

    const double now = monotonicSeconds(CLOCK_MONOTONIC);
    const double thread = monotonicSeconds(CLOCK_THREAD_CPUTIME_ID);
    const float stages[5] = {float((waited - start) * 1e3), float(appMs), float(renderMs),
                             float(finishMs),
                             lastThreadCpu_ > 0 ? float((thread - lastThreadCpu_) * 1e3) : 0.f};
    lastThreadCpu_ = thread;
    lastFrameEnd_ = now;
    if (render) {
        sfvr_perf_add_frame(&perf_, now, missed, stages, eyeMs, lastGpuMs_);
        ++frames_;
    }
    char line[256];
    if (sfvr_perf_poll(&perf_, now, line, sizeof line))
    {
        char eyes[48] = "n/a";
        if (gpuEyeFrames_)
            std::snprintf(eyes, sizeof eyes, "%.2f/%.2fms", gpuEyeSum_[0] / double(gpuEyeFrames_),
                          gpuEyeSum_[1] / double(gpuEyeFrames_));
        gpuEyeSum_[0] = gpuEyeSum_[1] = 0;
        gpuEyeFrames_ = 0;
        // render= split: game content (prepare), renderer build and upload, eye
        // issue. gpu_lag: eye 0's flush to the GPU starting it; gpu_tail: the GPU
        // finishing to the final wait returning.
        const double n = splitFrames_ ? double(splitFrames_) : 1.;
        char split[160] = "";
        std::snprintf(split, sizeof split, " content=%.2f build=%.2f issue=%.2f ahead=%d", splitSum_[0] / n,
                      splitSum_[1] / n, splitSum_[2] / n, int(prepareAhead_));
        char lag[64] = " gpu_lag=n/a";
        if (lagFrames_)
            std::snprintf(lag, sizeof lag, " gpu_lag=%.2f gpu_tail=%.2f", lagSum_ / double(lagFrames_),
                          tailSum_ / double(lagFrames_));
        splitSum_[0] = splitSum_[1] = splitSum_[2] = 0;
        splitFrames_ = 0;
        lagSum_ = tailSum_ = 0;
        lagFrames_ = 0;
        SDL_Log("%s gpu_eye=%s period=%.2fms eye=%dx%d state=%d%s%s%s", line, eyes,
                double(state.predictedDisplayPeriod) * 1e-6, eyes_[0].width, eyes_[0].height,
                int(state_), state.shouldRender ? "" : (forceRender_ ? " standby forced" : " standby"),
                split, lag);
    }
    return ended && (submitted || !render);
}

void OpenXrHost::shutdown() {
    for (auto &chain : eyes_) {
        if (!chain.framebuffers.empty())
            glDeleteFramebuffers(GLsizei(chain.framebuffers.size()), chain.framebuffers.data());
        if (chain.depth)
            glDeleteRenderbuffers(1, &chain.depth);
        if (chain.handle != XR_NULL_HANDLE)
            xrDestroySwapchain(chain.handle);
        chain = {};
    }
    if (gpu_.available)
        glDeleteQueries(GLsizei(gpu_.queries.size()), gpu_.queries.data());
    gpu_ = {};
    for (auto &space : aimSpace_)
        if (space != XR_NULL_HANDLE)
            xrDestroySpace(space), space = XR_NULL_HANDLE;
    if (play_ != XR_NULL_HANDLE)
        xrDestroySpace(play_), play_ = XR_NULL_HANDLE;
    if (view_ != XR_NULL_HANDLE)
        xrDestroySpace(view_), view_ = XR_NULL_HANDLE;
    if (actionSet_ != XR_NULL_HANDLE)
        xrDestroyActionSet(actionSet_), actionSet_ = XR_NULL_HANDLE;
    if (session_ != XR_NULL_HANDLE)
        xrDestroySession(session_), session_ = XR_NULL_HANDLE;
    if (instance_ != XR_NULL_HANDLE)
        xrDestroyInstance(instance_), instance_ = XR_NULL_HANDLE;
}

} // namespace

std::unique_ptr<Host> Host::create(SDL_Window *window, float eyeHeight, std::string &error) {
    auto host = std::make_unique<OpenXrHost>();
    if (!host->init(window, eyeHeight, error))
        return nullptr;
    return host;
}

} // namespace grpp::vr
