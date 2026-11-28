#pragma once
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
namespace pocket {
// Byte transport and child lifetime only; callers own UCI and search policy.
class EngineProcess {
  public:
    explicit EngineProcess(const std::string& executable, size_t maximumBufferedBytes = 65536)
        : maximumBufferedBytes_(maximumBufferedBytes) {
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets))
            throw std::runtime_error("engine socketpair failed");
        fd = sockets[0];
        fcntl(sockets[0], F_SETFD, FD_CLOEXEC);
        fcntl(sockets[1], F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
        int enabled = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#endif
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, sockets[1], STDIN_FILENO);
        posix_spawn_file_actions_adddup2(&actions, sockets[1], STDOUT_FILENO);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addclose(&actions, sockets[0]);
        posix_spawn_file_actions_addclose(&actions, sockets[1]);
        char* argv[] = {const_cast<char*>(executable.c_str()), nullptr};
        const int error = posix_spawn(&pid, executable.c_str(), &actions, nullptr, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
        close(sockets[1]);
        if (error) {
            close(fd);
            fd = -1;
            throw std::runtime_error("engine launch: " + std::string(std::strerror(error)));
        }
    }
    ~EngineProcess() {
        if (fd >= 0)
            close(fd);
        if (pid > 0) {
            // Always reap, including cancellation, timeout and malformed output.
            pid_t state;
            do {
                state = waitpid(pid, nullptr, WNOHANG);
            } while (state < 0 && errno == EINTR);
            if (state == 0) {
                kill(pid, SIGKILL);
                while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
                }
            }
        }
    }
    EngineProcess(const EngineProcess&) = delete;
    EngineProcess& operator=(const EngineProcess&) = delete;
    void send(const std::string& command) {
        const auto data = command + "\n";
        size_t offset = 0;
        while (offset < data.size()) {
#ifdef MSG_NOSIGNAL
            constexpr int flags = MSG_NOSIGNAL;
#else
            constexpr int flags = 0;
#endif
            const auto count = ::send(fd, data.data() + offset, data.size() - offset, flags);
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0)
                throw std::runtime_error("engine disconnected while writing");
            offset += static_cast<size_t>(count);
        }
    }
    std::string line(std::chrono::steady_clock::time_point deadline, const std::atomic<bool>* cancelled = nullptr) {
        for (;;) {
            if (cancelled && *cancelled)
                throw std::runtime_error("engine cancelled");
            if (std::chrono::steady_clock::now() >= deadline)
                throw std::runtime_error("engine timed out");
            const auto newline = pending.find('\n');
            if (newline != std::string::npos) {
                auto result = pending.substr(0, newline);
                pending.erase(0, newline + 1);
                if (!result.empty() && result.back() == '\r')
                    result.pop_back();
                return result;
            }
            pollfd item{fd, POLLIN, 0};
            const int ready = poll(&item, 1, 25);
            if (ready < 0 && errno == EINTR)
                continue;
            if (ready < 0)
                throw std::runtime_error("engine poll failed");
            if (!ready)
                continue;
            char buffer[4096];
            const auto count = read(fd, buffer, sizeof(buffer));
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0)
                throw std::runtime_error("engine exited without a result");
            pending.append(buffer, static_cast<size_t>(count));
            if (pending.size() > maximumBufferedBytes_)
                throw std::runtime_error("engine output line too long");
        }
    }

  private:
    int fd = -1;
    pid_t pid = -1;
    std::string pending;
    size_t maximumBufferedBytes_;
};
} // namespace pocket
