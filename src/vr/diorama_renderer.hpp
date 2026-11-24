#pragma once
// Stereo depth diorama for the VR build (GRPP_VR). The playfield is a world-
// locked screen in stage space; grid planes, stars and glyphs arriving from the
// distance sit behind it at their own depths, and each eye projects the real 3D
// positions. Draws keep the Enhanced phosphor look per eye.
#include "grpp/enhanced_artwork.hpp"
#include "grpp/render.hpp"
#include "grpp/vr_view.hpp"
#include <array>
#include <utility>
#include <vector>

namespace grpp::vr {

// Placement keys (docs/VR_ARCHITECTURE.md, "Key map"). Lengths in metres,
// angles in degrees. Environment overrides: GRPP_VR_<KEY>.
struct DioramaPlacement {
    float deckDistance = 1.5f;  // deck_distance: design eye to playfield centre
    float deckHeight = 1.2f;    // deck_height: stage height of the design eye (seated)
    float deckWidth = 1.2f;     // deck_width: world width; height follows the edition
    float deckDepthScale = .3f; // deck_depth_scale: 1 = true perspective, smaller flattens
    float deckPitch = 0;        // deck_pitch: 0 upright, tilts the top away like a table
    float tunnelForward = 1;    // deck_tunnel_forward: 0..1 of the way from deck to near fade
    float effectForward = .9f;  // deck_effect_forward: metres the largest effects reach
    float effectMedium = .55f;  // deck_effect_medium: shatters and rewards, share of that
    float effectSmall = .3f;    // deck_effect_small: impact rings, share of that
    float nearFade = .4f;       // deck_near_fade: forward content is gone by this distance
    float trailDepth = .25f;    // deck_trail_depth: metres the craft's oldest follower sinks behind the deck
    float craftRise = .9f;      // deck_craft_rise: metres the craft's core rises at a stage clear, at most the large effect reach
    float craftGlow = 1;        // deck_craft_glow: strength of the glow on the deck under the craft while it's up
    float pointerInPlay = 1;    // pointer_in_play: 1 runs the pointer to the craft in play
    float pointerPulse = .6f;   // pointer_pulse: how much the play pointer pulses with sound
    float hudLift = .14f;       // HUD plane in front of the playfield
    float backgroundGap = .05f; // grid and stars this far behind the playfield, away from it
    float hudPlane() const { return hudLift; }
    // Metres a draw of this effect class comes forward at its full share (lift 1).
    // Class 3 is the largest (the craft), 2 medium, 1 small; 0 is the deck.
    // Class 4 is the craft's trail (deck_trail_depth), which goes back, not forward.
    float effectReach(int effectClass) const;
    void applyEnvironment();    // GRPP_VR_DECK_DISTANCE, _DECK_HEIGHT, _DECK_WIDTH, ...
    void repair();              // clamps every key into its valid range
};

// How the canvas sits on the deck. The deck is always the world's size; a
// canvas that is the whole world maps 1:1, anything else (menus, the frontend,
// Original's raster) is a centred panel. Zero worldWidth means "the canvas is
// the deck", which is what the bench's viewport scenes use.
struct DeckLayout {
    int worldWidth = 0, worldHeight = 0;     // deck logical size
    float originX = 0, originY = 0, scale = 1; // deck = origin + scale * canvas
    float referenceHeight = 0;               // deck units of the flat game's screen height
    bool world = false;                      // the canvas is the whole world
    bool pointerOnHud = false;               // pointing at UI on the HUD plane (pause)
};
DeckLayout worldLayout(int worldWidth, int worldHeight, int viewHeight);
// fill: the panel's share of the deck height (width permitting).
DeckLayout panelLayout(int worldWidth, int worldHeight, int canvasWidth, int canvasHeight,
                       float fill = .75f);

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
// Stage position of a deck logical point at a draw depth ratio (0 or 1 =
// playfield, above 1 behind it, between 0 and 1 in front of it). lift is metres
// off the playfield along its normal (effects).
Vec3 deckPoint(const DioramaPlacement &, const DeckFrame &, float x, float y, float depth,
               bool background, bool hud = false, float lift = 0);
// Distance from the design eye of a layer in front of the playfield, and how
// much of it still shows there (1 on the deck, 0 at the near fade). crossing is
// the ratio at which the layer passes through the deck: 1 for glyphs, which land
// on the playfield, BackgroundCrossRatio for the grid and stars.
float forwardDistance(const DioramaPlacement &, float ratio, float crossing = 1);
float forwardFade(const DioramaPlacement &, float distance);
constexpr float ForwardEndRatio = .25f; // planes stop at game depth 128
// With the tunnel on, the grid and stars come through the deck at game depth
// 1280 rather than 512, so two to three planes of each layer are in front of it
// at once instead of one. From the design eye the picture is the same; only
// their distances change.
constexpr float BackgroundCrossRatio = 2.5f;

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
    void source(const Canvas &canvas, bool original, double decorativeFrameOffset,
                const DeckLayout &layout = {});
    const DeckLayout &layout() const { return layout_; }
    void reloadPages(const Assets &assets);

    // The menu pointer for the coming frame (aim pose at its display time).
    void pointer(const PointerState &state) override { pointer_ = state; }
    void prepareFrame(double predictedDisplaySeconds) override;
    void refreshPointer() override;
    void renderEye(int eye, const EyeView &view) override;
    bool playfieldPoint(const Ray &ray, float &x, float &y) const override;

    struct Stats {
        size_t beams = 0, spriteVertices = 0, commands = 0, depthBeams = 0, forwardBeams = 0,
               effectDraws = 0, gridDots = 0, gridRamps = 0;
        float nearestBackground = 0, farthestBackground = 0; // metres from the design eye
        float nearestForward = 0;                             // metres from the design eye
        float nearestEffect = 0;                              // metres from the design eye
        float deepestTrail = 0;                               // metres the trail sinks behind the deck
        bool pointerShown = false, pointerOnDeck = false, pointerToCraft = false;
        float pointerColour[3]{}, pointerLight = 0, craftPresence = 0;
        float craftX = -1, craftY = -1; // deck logical, -1 when the canvas has no craft
        float craftLift = 0;            // metres the craft (its core in the exit) is off the deck
        float glowStrength = 0;         // the craft's glow on the deck: light at its middle
        float glowRadius = 0;           // and its radius, metres (0 when there's no glow)
        float glowColour[3]{};          // its colour
        float pointerEnd[3]{};          // where the play pointer ends, stage space
        float buildMs = 0, uploadMs = 0; // CPU: resampling and placement, then the uploads
    };
    const Stats &stats() const { return stats_; }
    // FNV-1a over the built beams, sprite vertices and draw runs (bench exactness checks).
    uint64_t contentHash() const;
    // Beam quads end where their light rounds away (on by default; GRPP_VR_TIGHT_BEAMS=0 off).
    void tightBeams(bool on) { tightBeams_ = on; }
    // The craft's glow on the deck while it's up (on by default; the bench turns it off to compare).
    void craftGlow(bool on) { craftGlow_ = on; }

  private:
    // Five RGBA32F texels in the beam texture.
    struct BeamInstance {
        float a[4], b[4], tint[4], ramp[4], style[4];
    };
    static constexpr int BeamsPerRow = 800;
    void uploadBeams();
    struct SpriteVertex {
        float position[3], uv[2], foreground[4], background[4], uvBounds[4], info[4], step[2];
    };
    enum class Kind { Sprites, Glow, Beams };
    struct Command {
        Kind kind;
        unsigned texture;
        size_t first, count;
        // The eye's depth, for the pointer and for effects in depth: 0 none,
        // 1 written always (the HUD), 2 tested and written (effect sprites),
        // 3 tested only (effect beams, which are light).
        int depth = 0;
    };
    struct PointerVertex {
        float position[3], other[3], info[4]; // info: kind (0 beam, 1 dot), side, u, v
    };
    void buildPointer();
    // The play pointer's target and look, updated once per prepareFrame.
    bool craftSeen_ = false;
    Vec3 craftAt_{};
    // The craft's glow on the deck under it while it's up: where it is, its
    // size and colour, and its strength as shown (smoothed, so it fades out
    // where the craft was when the craft goes).
    float glowX_ = 0, glowY_ = 0, glowSize_ = 0, glowA_ = 0, glowShown_ = 0;
    std::array<float, 3> glowColour_{};
    void addCraftGlow();
    // The craft's height off the deck as shown, smoothed at display time.
    float craftHoverA_ = 0, craftHoverB_ = 0, craftHoverShown_ = 0;
    double frameStep_ = -1;
    bool craftGlow_ = true;
    float craftPresence_ = 0, pointerLight_ = 1, craftFadeStart_ = .7f;
    std::array<float, 3> pointerColour_{.55f, .95f, 1.f};
    double lastSeconds_ = -1;
    void drawPointer(const float *viewProjection, int width, int height, bool depth);
    enum class Bucket { Behind, Play, Trail, Effect1, Effect2, Effect3, Hud, Forward, Count };
    static bool lifted(Bucket b) { return b >= Bucket::Trail && b <= Bucket::Effect3; }
    // Per-frame scratch kept between frames so its storage is reused.
    Canvas gridScratch_, starScratch_;
    std::array<std::vector<std::pair<const Draw *, bool>>, size_t(Bucket::Count)> lists_;
    void build(const Canvas &canvas);
    Bucket bucket(const Draw &d, bool star) const;
    void addDraw(const Draw &d, bool star, Bucket where);
    void addBeam(const Draw &d, bool background, Bucket where);
    void addSprite(const Draw &d, Bucket where);
    void addQuad(const std::array<std::array<float, 2>, 4> &logical, const std::array<float, 8> &uv,
                 const SpriteVertex &style, Kind kind, unsigned texture, Bucket where,
                 float lift = 0);
    float reachOf(Bucket where) const;
    float liftOf(const Draw &d, Bucket where, bool end);
    Vec3 place(float x, float y, float depth, bool background, bool hud, float lift) const;
    float deckX(float x) const { return active_.originX + active_.scale * x; }
    float deckY(float y) const { return active_.originY + active_.scale * y; }
    void ensureTargets(int width, int height);

    const Assets &assets_;
    DioramaPlacement placement_;
    DeckFrame frame_;
    const Canvas *source_ = nullptr;
    DeckLayout layout_, active_;
    PointerState pointer_;
    std::vector<PointerVertex> pointerVertices_;
    unsigned pointerProgram_ = 0, pointerVao_ = 0, pointerBuffer_ = 0, depth_ = 0;
    float canvasWidth_ = 240, canvasHeight_ = 320;
    std::array<float, 24> hudRects_{}; // up to six HUD rectangles, deck logical x0 y0 x1 y1
    int hudRectCount_ = 0;
    bool original_ = false, sourceOriginal_ = false;
    double offset_ = 0;
    std::vector<BeamInstance> beams_;
    std::vector<SpriteVertex> sprites_;
    std::vector<Command> commands_;
    Raster565 raster_;
    std::vector<Rgba> rasterPixels_;
    int rasterWidth_ = 0, rasterHeight_ = 0;
    std::array<unsigned, 10> pages_{};
    // Enhanced artwork, as the flat Enhanced renderer loads it (mipmapped here).
    std::array<unsigned, EnhancedArtworkCount> artwork_{};
    std::array<std::array<int, 2>, EnhancedArtworkCount> artworkSize_{};
    unsigned rasterTexture_ = 0;
    unsigned spritePrograms_[2]{}, beamProgram_ = 0, resolveProgram_ = 0;
    unsigned spriteVao_ = 0, spriteBuffer_ = 0, beamVao_ = 0, beamBuffer_ = 0, resolveVao_ = 0;
    unsigned accumulation_ = 0, radiance_ = 0, coverage_ = 0;
    int targetWidth_ = 0, targetHeight_ = 0;
    std::array<float, 16> clipPlanes_{};
    Stats stats_;
    bool tightBeams_ = true;
    bool hudOnRay_ = false; // panels: the HUD plane along the design eye's rays
    unsigned beamTexture_ = 0, beamIndices_ = 0;
    int beamRows_ = 0;
    size_t beamQuads_ = 0;
};

} // namespace grpp::vr
