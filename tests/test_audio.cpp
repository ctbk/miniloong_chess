#include "audio.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace pocket;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int main(int argc, char** argv) {
    try {
        check(argc == 2, "Expected a disposable stock volume path");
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
        const std::string volume = argv[1];
        const auto writeLevel = [&](const char* value) { std::ofstream(volume) << value; };
        const auto readLevel = [&] {
            int level = -1;
            check(bool(std::ifstream(volume) >> level), "Read back saved stock volume");
            return level;
        };
        writeLevel("0\n");
        {
            Audio stock("assets", {}, volume);
            check(!stock.play(SoundEffect::Move) && !(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO),
                  "Stock mute at startup doesn't open audio");
            stock.stepStockVolume(-1);
            check(readLevel() == 0, "Stock volume stops at zero");
            stock.stepStockVolume(1);
            check(readLevel() == 1 && stock.play(SoundEffect::Move), "Volume up persists and resumes playback");
            stock.stepStockVolume(-1);
            check(readLevel() == 0 && !stock.play(SoundEffect::Solution), "Volume down persists mute");
        }
        writeLevel("10");
        {
            Audio stock("assets", {}, volume);
            stock.stepStockVolume(1);
            check(readLevel() == 10 && stock.play(SoundEffect::Move), "Stock volume stops at ten");
        }
        writeLevel("0garbage\n");
        {
            Audio stock("assets", {}, volume);
            stock.stepStockVolume(1);
            check(stock.play(SoundEffect::Move), "Malformed stock level does not mute ordinary playback");
            std::string value;
            std::ifstream(volume) >> value;
            check(value == "0garbage", "Malformed stock level is not overwritten");
        }
        writeLevel("0");
        {
            Audio stock("assets", {}, volume);
            std::filesystem::remove(volume);
            std::filesystem::create_directory(volume);
            stock.stepStockVolume(1);
            check(!stock.play(SoundEffect::Move), "Failed stock write preserves the last known mute");
            std::filesystem::remove(volume);
        }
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
