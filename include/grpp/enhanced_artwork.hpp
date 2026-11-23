#pragma once
// Enhanced mode's hi-res RGBA artwork (title logos, splash, announcements, the
// level arrow). Presentation only: it replaces source sprites in the flat
// Enhanced renderer and the VR diorama, never in Original.
#include "grpp/assets.hpp"
#include "grpp/render.hpp"
#include <array>
#include <filesystem>
#include <vector>

namespace grpp {
enum class EnhancedArtwork { StandardTitle, AofTitle, Splash, GotYou, LevelUp, SheepieSave,
                             LevelArrow, Count, None = -1 };
constexpr size_t EnhancedArtworkCount = size_t(EnhancedArtwork::Count);
struct ArtworkImage {
    int width = 0, height = 0;
    std::vector<Rgba> pixels; // premultiplied, top row first
};
// Loads one artwork file from the asset root. False when it isn't there;
// throws when it's there but isn't a 32-bit top-left TGA.
bool loadEnhancedArtwork(const std::filesystem::path &root, EnhancedArtwork, ArtworkImage &);
// Which artwork replaces this draw, if any.
EnhancedArtwork enhancedArtworkFor(const Draw &, bool arse);
} // namespace grpp
