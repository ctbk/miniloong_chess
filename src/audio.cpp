#include "audio.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>

namespace pocket {
namespace {
constexpr std::array<int, 11> stockGains{{0, 1, 2, 5, 11, 24, 40, 51, 64, 81, SDL_MIX_MAXVOLUME}};
constexpr int maxStockVolume = static_cast<int>(stockGains.size()) - 1;
}

Audio::Audio(std::string assets, std::string fallbackAssets, std::string stockVolumePath)
    : assets_(std::move(assets)), fallbackAssets_(std::move(fallbackAssets)),
      stockVolumePath_(std::move(stockVolumePath)) {
    if (stockVolumePath_.empty())
        return;
    std::ifstream input(stockVolumePath_);
    int level = 0;
    if ((input >> level) && (input >> std::ws).eof() && level >= 0 && level <= maxStockVolume)
        stockVolume_ = level;
    else
        std::cerr << "RG35XX stock volume unavailable; leaving playback unchanged\n";
}

void Audio::stepStockVolume(int step) {
    if (stockVolume_ < 0 || stockVolumePath_.empty() || !step)
        return;
    const int next = std::clamp(stockVolume_ + (step > 0 ? 1 : -1), 0, maxStockVolume);
    if (next == stockVolume_)
        return;
    std::ofstream output(stockVolumePath_);
    output << next << '\n';
    output.close();
    if (!output) {
        std::cerr << "Could not set RG35XX stock volume; keeping the last level\n";
        stockVolumePath_.clear();
        return;
    }
    stockVolume_ = next;
    if (!stockVolume_ && device_)
        SDL_ClearQueuedAudio(device_);
}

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
    // Bound the conversion buffer for untrusted audio.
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
        const int changes = stockVolume_ < 0 ? SDL_AUDIO_ALLOW_ANY_CHANGE
                                           : SDL_AUDIO_ALLOW_ANY_CHANGE & ~SDL_AUDIO_ALLOW_FORMAT_CHANGE;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &actual, changes);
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
    if (effect == SoundEffect::None || stockVolume_ == 0)
        return false;
    if (!initialize())
        return false;
    const auto& clip = clips_[effect == SoundEffect::StreakFailure ? 2 : effect == SoundEffect::Solution ? 1 : 0];
    const auto length = static_cast<Uint32>(clip.size());
    const Uint8* samples = clip.data();
    if (stockVolume_ > 0 && stockVolume_ < maxStockVolume) {
        scaledClip_.assign(clip.size(), 0);
        SDL_MixAudioFormat(scaledClip_.data(), samples, AUDIO_S16SYS, length, stockGains[stockVolume_]);
        samples = scaledClip_.data();
    }
    // A newer landing supersedes stale queued sound; never grow an audio backlog.
    SDL_ClearQueuedAudio(device_);
    if (SDL_QueueAudio(device_, samples, length) != 0)
        return false;
    SDL_PauseAudioDevice(device_, 0);
    return true;
}
} // namespace pocket
