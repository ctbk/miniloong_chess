#pragma once
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

namespace pocket {
// Ownership handed over by the handheld launcher's exec. Construct before App so
// destruction happens only after its engine, SDL and database resources close.
class RuntimeDirectory {
  public:
    explicit RuntimeDirectory(const char* executable) {
        const auto* value = std::getenv("POCKET_RUNTIME_DIR");
        if (!value || !*value)
            return;
        try {
            namespace fs = std::filesystem;
            const fs::path directory(value);
            const auto name = directory.filename().string();
            const std::string prefix = "pocket-chess.";
            if (!directory.is_absolute() || name.size() != prefix.size() + 6 || name.rfind(prefix, 0) != 0 ||
                !std::all_of(name.begin() + prefix.size(), name.end(),
                             [](unsigned char c) { return std::isalnum(c); }) ||
                fs::symlink_status(directory).type() != fs::file_type::directory ||
                fs::symlink_status(directory / "owner.pid").type() != fs::file_type::regular ||
                fs::canonical(executable) != fs::canonical(directory) / "pocket-chess")
                throw std::runtime_error("invalid directory or executable");
            std::ifstream owner(directory / "owner.pid");
            long long pid;
            std::string extra;
            if (!(owner >> pid) || pid != getpid() || (owner >> extra))
                throw std::runtime_error("launcher PID does not match app PID");
            directory_ = fs::canonical(directory);
        } catch (const std::exception& error) {
            std::cerr << "Runtime cleanup disabled: " << error.what() << '\n';
        }
    }
    ~RuntimeDirectory() {
        if (directory_.empty())
            return;
        namespace fs = std::filesystem;
        std::error_code error;
        if (fs::symlink_status(directory_, error).type() != fs::file_type::directory)
            return;
        // Fixed names only, never recursive deletion or following an engines
        // directory symlink. Unknown files are left untouched.
        if (fs::symlink_status(directory_ / "engines", error).type() == fs::file_type::directory) {
            fs::remove(directory_ / "engines/stockfish-11", error);
            fs::remove(directory_ / "engines", error);
        }
        fs::remove(directory_ / "pocket-chess", error);
        fs::remove(directory_ / "owner.pid", error);
        fs::remove(directory_, error);
        if (error)
            std::cerr << "Runtime cleanup incomplete: " << error.message() << '\n';
    }
    RuntimeDirectory(const RuntimeDirectory&) = delete;
    RuntimeDirectory& operator=(const RuntimeDirectory&) = delete;

  private:
    std::filesystem::path directory_;
};
} // namespace pocket
