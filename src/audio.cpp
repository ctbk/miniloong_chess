#include "audio.hpp"
#include <iostream>

namespace pocket {
Audio::~Audio() {
    if (device_)
        SDL_CloseAudioDevice(device_);
    if (initialized_)
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool Audio::load(const char* name, std::vector<Uint8>& clip, const SDL_AudioSpec& output) {
    SDL_AudioSpec source{};
    Uint8* data = nullptr;
    Uint32 length = 0;
    const std::string relative = std::string("/sounds/") + name;
    if (!SDL_LoadWAV((assets_ + relative).c_str(), &source, &data, &length) &&
        (fallbackAssets_.empty() || !SDL_LoadWAV((fallbackAssets_ + relative).c_str(), &source, &data, &length)))
        return false;
    SDL_AudioCVT conversion{};
    const int needed = SDL_BuildAudioCVT(&conversion, source.format, source.channels, source.freq, output.format,
                                         output.channels, output.freq);
    // Bundled clips are under five seconds. Bound malformed/custom replacements.
    if (needed < 0 || length > 1024 * 1024 || conversion.len_mult <= 0 || conversion.len_mult > 256) {
        SDL_FreeWAV(data);
        return false;
    }
    clip.assign(data, data + length);
    SDL_FreeWAV(data);
    if (needed) {
        conversion.len = static_cast<int>(length);
        clip.resize(static_cast<size_t>(length) * conversion.len_mult);
        conversion.buf = clip.data();
        if (SDL_ConvertAudio(&conversion) < 0)
            return false;
        clip.resize(conversion.len_cvt);
    }
    return !clip.empty();
}

bool Audio::initialize() {
    if (tried_)
        return device_ != 0;
    tried_ = true;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        initialized_ = true;
        SDL_AudioSpec desired{}, actual{};
        desired.freq = 22050;
        desired.format = AUDIO_S16SYS;
        desired.channels = 1;
        desired.samples = 512;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &actual, SDL_AUDIO_ALLOW_ANY_CHANGE);
        if (device_ && load("move.wav", clips_[0], actual) && load("solution.wav", clips_[1], actual) &&
            load("streak-failure.wav", clips_[2], actual))
            return true;
    }
    std::cerr << "Sounds unavailable; continuing silently: " << SDL_GetError() << '\n';
    if (device_)
        SDL_CloseAudioDevice(device_);
    device_ = 0;
    clips_ = {};
    return false; // No retries/log storm when a handheld has no audio device.
}

bool Audio::play(SoundEffect effect) {
    if (effect == SoundEffect::None)
        return false;
    if (!initialize())
        return false;
    const auto& clip = clips_[effect == SoundEffect::StreakFailure ? 2 : effect == SoundEffect::Solution ? 1 : 0];
    // A newer landing supersedes stale queued sound; never grow an audio backlog.
    SDL_ClearQueuedAudio(device_);
    if (SDL_QueueAudio(device_, clip.data(), static_cast<Uint32>(clip.size())) != 0)
        return false;
    SDL_PauseAudioDevice(device_, 0);
    return true;
}
} // namespace pocket
