#include "runtime_directory.hpp"
#include <stdexcept>

namespace fs = std::filesystem;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto root = fs::absolute(argv[1])/ ("runtime-fixture-" + std::to_string(getpid()));
    try {
        fs::create_directory(root);
        auto fixture = [&] {
            const auto dir = root/"pocket-chess.ABC123";
            fs::create_directories(dir/"engines");
            std::ofstream(dir/"pocket-chess") << "fixture";
            std::ofstream(dir/"engines/stockfish-11") << "fixture";
            std::ofstream(dir/"owner.pid") << getpid() << '\n';
            setenv("POCKET_RUNTIME_DIR", dir.c_str(), 1);
            return dir;
        };
        auto dir = fixture();
        { pocket::RuntimeDirectory runtime((dir/"pocket-chess").c_str());
          check(fs::exists(dir/"engines/stockfish-11"), "Engine remains available until app teardown"); }
        check(!fs::exists(dir), "Owned staging directory is removed at shutdown");
        dir = fixture();
        std::ofstream(dir/"owner.pid") << getpid()+1 << '\n';
        { pocket::RuntimeDirectory runtime((dir/"pocket-chess").c_str()); }
        check(fs::exists(dir/"pocket-chess"), "A different launch's directory is never cleaned");
        std::ofstream(dir/"owner.pid") << getpid() << '\n';
        { pocket::RuntimeDirectory runtime(argv[0]); }
        check(fs::exists(dir/"pocket-chess"), "Executable identity must match the staged path");
        const auto outside = root/"outside"; fs::create_directory(outside);
        std::ofstream(outside/"stockfish-11") << "must survive";
        fs::remove(dir/"engines/stockfish-11"); fs::remove(dir/"engines");
        fs::create_directory_symlink(outside, dir/"engines");
        { pocket::RuntimeDirectory runtime((dir/"pocket-chess").c_str()); }
        check(fs::exists(outside/"stockfish-11"), "Cleanup never follows an engines symlink");
        fs::remove(dir/"engines"); fs::remove(dir);
        fs::remove(outside/"stockfish-11"); fs::remove(outside); fs::remove(root);
        unsetenv("POCKET_RUNTIME_DIR");
        std::cout << "Runtime directory ownership tests passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
