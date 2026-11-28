#pragma once
#include "sound_settings.hpp"
#include <SDL.h>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace pocket {
// Predecoded, short PCM clips. No decoder, disk access per move, polling, or
// rendering deadlines: SDL drains a bounded queue on its audio thread.
class Audio {
  public:
    explicit Audio(std::string assets, std::string fallbackAssets = {})
        : assets_(std::move(assets)), fallbackAssets_(std::move(fallbackAssets)) {}
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;
    bool play(SoundEffect effect);

  private:
    bool initialize();
    bool load(const char* name, std::vector<Uint8>& clip, const SDL_AudioSpec& output);
    std::string assets_, fallbackAssets_;
    SDL_AudioDeviceID device_ = 0;
    std::array<std::vector<Uint8>, 3> clips_;
    bool tried_ = false, initialized_ = false;
};
} // namespace pocket
