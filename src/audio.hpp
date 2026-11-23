#pragma once
#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <vector>

namespace grpp {
class Audio {
  public:
    // device false loads the samples and mixes on request (render) without
    // opening a playback device, for offline checks.
    explicit Audio(const std::filesystem::path &assets, bool arse = false, bool device = true);
    ~Audio();
    void play(size_t index, int hundredthDecibels = -1000, bool loop = false);
    void stop();
    // RMS of the most recently mixed block (both channels, after the clip),
    // written by the audio thread and read lock-free from anywhere. Blocks are
    // what the device asks for at once, usually 5 to 21 ms.
    float level() const { return level_.load(std::memory_order_relaxed); }
    // Mixes count interleaved stereo floats into out exactly as playback does,
    // and updates level(). Used by the device callback and by offline checks.
    void render(float *out, int count);

  private:
    struct Voice {
        size_t position = 0;
        bool playing = false, loop = false;
        float gain = 1;
    };
    static void SDLCALL callback(void *userdata, SDL_AudioStream *stream, int additional,
                                 int total);
    void feed(SDL_AudioStream *stream, int additional);
    std::array<std::vector<float>, 40> samples_;
    std::array<Voice, 40> voices_{};
    std::mutex mutex_;
    SDL_AudioStream *stream_ = nullptr;
    std::atomic<float> level_{0};
};
} // namespace grpp
