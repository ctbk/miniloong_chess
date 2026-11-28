#include "audio.hpp"
#include <iostream>

using namespace pocket;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int main() {
    try {
        // This test opens only SDL's dummy audio backend, never a real speaker.
        check(SDL_setenv("SDL_AUDIODRIVER","dummy",1) == 0, "Set dummy audio");
        {
            Audio audio("assets");
            check(!audio.play(SoundEffect::None) && !(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO),
                  "Silent policy never initializes an audio device");
            check(audio.play(SoundEffect::Move) && audio.play(SoundEffect::Solution) && audio.play(SoundEffect::StreakFailure),
                  "All bundled WAVs play on dummy device");
            for (int i=0; i<50; ++i) check(audio.play(SoundEffect::Move), "Repeated playback replaces bounded queue");
        }
        check(!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO), "Audio resources close cleanly");
        {
            Audio missing("assets/no-such-directory");
            check(!missing.play(SoundEffect::Move) && !missing.play(SoundEffect::Solution) && !missing.play(SoundEffect::StreakFailure),
                  "Missing assets disable audio without throwing/retrying");
        }
        check(SDL_setenv("SDL_AUDIODRIVER","pocket-no-such-driver",1) == 0, "Select unavailable audio backend");
        {
            Audio unavailable("assets");
            check(!unavailable.play(SoundEffect::Move) && !unavailable.play(SoundEffect::Solution) && !unavailable.play(SoundEffect::StreakFailure),
                  "No device is nonfatal");
        }
        SDL_Quit();
        std::cout << "SDL audio tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; SDL_Quit(); return 1; }
}
