#pragma once
// Stereo depth diorama for the VR build (GRPP_VR). The playfield is a world-
// locked screen in stage space; grid planes, stars and glyphs arriving from the
// distance sit behind it at their own depths, and each eye projects the real 3D
// positions. Draws keep the Enhanced phosphor look per eye.
#include "grpp/render.hpp"
#include "grpp/vr_view.hpp"
#include <array>
#include <vector>

namespace grpp::vr {

// Placement keys (docs/VR_ARCHITECTURE.md, "Key map"). Lengths in metres,
// angles in degrees. Environment overrides: GRPP_VR_<KEY>.
struct DioramaPlacement {
    float deckDistance = 1.5f;  // deck_distance: design eye to playfield centre
    float deckHeight = 1.2f;    // deck_height: stage height of the design eye (seated)
    float deckWidth = 0.9f;     // deck_width: playfield width; height follows the edition
    float deckDepthScale = .3f; // deck_depth_scale: 1 = true perspective, smaller flattens
    float deckPitch = 0;        // deck_pitch: 0 upright, tilts the top away like a table
    float hudLift = .03f;       // HUD plane in front of the playfield
    float backgroundGap = .05f; // grid and stars never closer than this behind the playfield
    void applyEnvironment();    // GRPP_VR_DECK_DISTANCE, _DECK_HEIGHT, _DECK_WIDTH, ...
    void repair();              // clamps every key into its valid range
};

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

// The deck's frame in stage space for one logical size and placement.
struct DeckFrame {
    Vec3 centre, right, up, normal; // normal points toward the viewer
    Vec3 designEye;                 // virtual eye the depth layers are built from
    float width = 0, height = 0;
    int logicalWidth = 240, logicalHeight = 320;
};
DeckFrame deckFrame(const DioramaPlacement &, int logicalWidth, int logicalHeight);
// Stage position of a logical point at a draw depth ratio (0 or 1 = playfield).
Vec3 deckPoint(const DioramaPlacement &, const DeckFrame &, float x, float y, float depth,
               bool background, bool hud = false);

class DioramaRenderer final : public EyeRenderer {
  public:
    // Needs the host's current GLES 3 context with glad loaded. The desktop glad
    // table skips GL 3.3 names on a GLES context, so pass the context's
    // GetProcAddress to fill the GLES 3.0 instancing entry point it needs.
    using Loader = void *(*)(const char *);
    explicit DioramaRenderer(const Assets &assets, DioramaPlacement placement = {},
                             Loader loader = nullptr);
    ~DioramaRenderer() override;
    DioramaRenderer(const DioramaRenderer &) = delete;
    DioramaRenderer &operator=(const DioramaRenderer &) = delete;

    void placement(const DioramaPlacement &placement);
    const DioramaPlacement &placement() const { return placement_; }
    const DeckFrame &frame() const { return frame_; }
    // The presentation the next prepareFrame builds from. The canvas must stay
    // valid until prepareFrame returns. Original shows its raster on the deck.
    void source(const Canvas &canvas, bool original, double decorativeFrameOffset);
    void reloadPages(const Assets &assets);

    void prepareFrame(double predictedDisplaySeconds) override;
    void renderEye(int eye, const EyeView &view) override;
    bool playfieldPoint(const Ray &ray, float &x, float &y) const override;

    struct Stats {
        size_t beams = 0, spriteVertices = 0, commands = 0, depthBeams = 0;
        float nearestBackground = 0, farthestBackground = 0; // metres from the design eye
    };
    const Stats &stats() const { return stats_; }

  private:
    struct BeamInstance {
        float a[3], b[3], tint[4], ramp[4], style[4];
    };
    struct SpriteVertex {
        float position[3], uv[2], foreground[4], background[4], uvBounds[4], info[4], step[2];
    };
    enum class Kind { Sprites, Glow, Beams };
    struct Command {
        Kind kind;
        unsigned texture;
        size_t first, count;
    };
    void build(const Canvas &canvas);
    void addBeam(const Draw &d, bool background, bool hud);
    void addSprite(const Draw &d, bool hud);
    void addQuad(const std::array<std::array<float, 2>, 4> &logical, const std::array<float, 8> &uv,
                 const SpriteVertex &style, Kind kind, unsigned texture, bool hud);
    void ensureTargets(int width, int height);

    const Assets &assets_;
    DioramaPlacement placement_;
    DeckFrame frame_;
    const Canvas *source_ = nullptr;
    bool original_ = false, sourceOriginal_ = false;
    double offset_ = 0;
    std::vector<BeamInstance> beams_;
    std::vector<SpriteVertex> sprites_;
    std::vector<Command> commands_;
    Raster565 raster_;
    std::vector<Rgba> rasterPixels_;
    int rasterWidth_ = 0, rasterHeight_ = 0;
    std::array<unsigned, 10> pages_{};
    unsigned rasterTexture_ = 0;
    unsigned spritePrograms_[2]{}, beamProgram_ = 0, resolveProgram_ = 0;
    unsigned spriteVao_ = 0, spriteBuffer_ = 0, beamVao_ = 0, beamBuffer_ = 0, resolveVao_ = 0;
    unsigned accumulation_ = 0, radiance_ = 0, coverage_ = 0;
    int targetWidth_ = 0, targetHeight_ = 0;
    std::array<float, 16> clipPlanes_{};
    Stats stats_;
};

} // namespace grpp::vr
