#pragma once

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace cz {

struct RockyAptResult {
    enum class State { Current, Available, NotEnrolled, Error, Installed };
    State state = State::Error;
    std::string version;
    std::string error_stage;
};

inline bool rocky_apt_valid_version(std::string version) {
    constexpr std::size_t kMaxVersionLen = 48;
    if (version.empty() || version.size() > kMaxVersionLen) {
        return false;
    }

    const auto is_ascii_digit = [](char c) -> bool {
        return c >= '0' && c <= '9';
    };

    std::size_t i = 0;
    const std::size_t n = version.size();

    // Parse three dot-separated ASCII numeric segments: [0-9]+\.[0-9]+\.[0-9]+
    for (int part = 0; part < 3; ++part) {
        if (part > 0) {
            if (i >= n || version[i] != '.') {
                return false;
            }
            ++i;
        }
        const std::size_t start = i;
        while (i < n && is_ascii_digit(version[i])) {
            ++i;
        }
        if (i == start) {
            return false;
        }
    }

    // Parse literal "+rocky"
    constexpr char kSuffix[] = "+rocky";
    constexpr std::size_t kSuffixLen = sizeof(kSuffix) - 1;
    if (n - i < kSuffixLen + 1) {
        return false;
    }
    if (version.compare(i, kSuffixLen, kSuffix) != 0) {
        return false;
    }
    i += kSuffixLen;

    // Parse [1-9][0-9]*
    if (version[i] < '1' || version[i] > '9') {
        return false;
    }
    ++i;
    while (i < n && is_ascii_digit(version[i])) {
        ++i;
    }

    return i == n;
}

namespace detail {

struct RockyAptExecOutput {
    bool ok = false;
    bool overflow = false;
    int exit_code = -1;
    std::string stdout_data;
};

inline RockyAptExecOutput rocky_apt_exec(const std::string& command) {
    constexpr std::size_t kMaxCaptureBytes = 256;
    RockyAptExecOutput result;

    std::FILE* pipe = ::popen(command.c_str(), "r");
    if (pipe == nullptr) {
        return result;
    }

    result.stdout_data.reserve(kMaxCaptureBytes);
    bool read_error = false;
    char buf[256];

    for (;;) {
        const std::size_t count = std::fread(buf, 1, sizeof(buf), pipe);
        if (count > 0) {
            if (result.stdout_data.size() < kMaxCaptureBytes) {
                const std::size_t take =
                    (std::min)(count, kMaxCaptureBytes - result.stdout_data.size());
                result.stdout_data.append(buf, take);
                if (take < count) {
                    result.overflow = true;
                }
            } else {
                result.overflow = true;
            }
        }

        if (count < sizeof(buf)) {
            if (std::feof(pipe)) {
                break;
            }
            if (std::ferror(pipe)) {
                if (errno == EINTR) {
                    std::clearerr(pipe);
                    continue;
                }
                read_error = true;
                break;
            }
        }
    }

    const int status = ::pclose(pipe);
    if (read_error || status == -1 || !WIFEXITED(status)) {
        return result;
    }

    result.ok = true;
    result.exit_code = WEXITSTATUS(status);
    return result;
}

struct RockyAptCheckOutput {
    bool ok = false;
    bool overflow = false;
    bool signaled = false;
    int exit_code = -1;
    int term_signal = 0;
    std::string stdout_data;
    std::string stderr_data;
};

inline void rocky_apt_set_cloexec(int fd) {
    const int flags = ::fcntl(fd, F_GETFD);
    if (flags >= 0) {
        (void)::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
}

inline RockyAptCheckOutput rocky_apt_exec_check() {
    constexpr std::size_t kMaxStdoutBytes = 256;
    constexpr std::size_t kMaxStderrBytes = 2048;
    RockyAptCheckOutput result;

    int stdout_pipe[2] = {-1, -1};
    int stderr_pipe[2] = {-1, -1};
    if (::pipe(stdout_pipe) != 0) {
        return result;
    }
    if (::pipe(stderr_pipe) != 0) {
        ::close(stdout_pipe[0]);
        ::close(stdout_pipe[1]);
        return result;
    }

    rocky_apt_set_cloexec(stdout_pipe[0]);
    rocky_apt_set_cloexec(stdout_pipe[1]);
    rocky_apt_set_cloexec(stderr_pipe[0]);
    rocky_apt_set_cloexec(stderr_pipe[1]);

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(stdout_pipe[0]);
        ::close(stdout_pipe[1]);
        ::close(stderr_pipe[0]);
        ::close(stderr_pipe[1]);
        return result;
    }

    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull < 0) {
            ::_exit(125);
        }

        auto move_above_stdio = [](int& fd) -> bool {
            if (fd >= 0 && fd <= 2) {
                const int moved = ::fcntl(fd, F_DUPFD, 3);
                if (moved < 0) {
                    return false;
                }
                ::close(fd);
                fd = moved;
            }
            return true;
        };

        if (!move_above_stdio(devnull) ||
            !move_above_stdio(stdout_pipe[1]) ||
            !move_above_stdio(stderr_pipe[1])) {
            ::_exit(125);
        }

        if (::dup2(devnull, STDIN_FILENO) < 0 ||
            ::dup2(stdout_pipe[1], STDOUT_FILENO) < 0 ||
            ::dup2(stderr_pipe[1], STDERR_FILENO) < 0) {
            ::_exit(125);
        }

        ::close(devnull);
        ::close(stdout_pipe[1]);
        ::close(stderr_pipe[1]);
        if (stdout_pipe[0] > 2) {
            ::close(stdout_pipe[0]);
        }
        if (stderr_pipe[0] > 2) {
            ::close(stderr_pipe[0]);
        }

        char arg0[] = "/usr/bin/timeout";
        char arg1[] = "-k";
        char arg2[] = "5s";
        char arg3[] = "90s";
        char arg4[] = "/usr/lib/hermes-gadget/rocky-apt";
        char arg5[] = "check";
        char* const argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, nullptr};
        ::execv(arg0, argv);
        ::_exit(errno == ENOENT ? 127 : 126);
    }

    ::close(stdout_pipe[1]);
    ::close(stderr_pipe[1]);

    result.stdout_data.reserve(kMaxStdoutBytes);
    result.stderr_data.reserve(kMaxStderrBytes);

    int out_fd = stdout_pipe[0];
    int err_fd = stderr_pipe[0];
    bool read_error = false;

    auto drain_fd = [&](int& fd, std::string& dst, std::size_t max_bytes, bool track_overflow) {
        char buf[256];
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            const std::size_t count = static_cast<std::size_t>(n);
            if (dst.size() < max_bytes) {
                const std::size_t take = (std::min)(count, max_bytes - dst.size());
                dst.append(buf, take);
                if (track_overflow && take < count) {
                    result.overflow = true;
                }
            } else if (track_overflow) {
                result.overflow = true;
            }
        } else if (n == 0) {
            ::close(fd);
            fd = -1;
        } else if (errno != EINTR) {
            read_error = true;
            ::close(fd);
            fd = -1;
        }
    };

    while (out_fd >= 0 || err_fd >= 0) {
        struct pollfd fds[2] = {};
        nfds_t nfds = 0;
        int out_idx = -1;
        int err_idx = -1;
        if (out_fd >= 0) {
            out_idx = static_cast<int>(nfds);
            fds[nfds].fd = out_fd;
            fds[nfds].events = POLLIN;
            ++nfds;
        }
        if (err_fd >= 0) {
            err_idx = static_cast<int>(nfds);
            fds[nfds].fd = err_fd;
            fds[nfds].events = POLLIN;
            ++nfds;
        }

        const int rc = ::poll(fds, nfds, -1);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            read_error = true;
            break;
        }

        if (out_idx >= 0 && (fds[out_idx].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))) {
            if (fds[out_idx].revents & POLLNVAL) {
                read_error = true;
                ::close(out_fd);
                out_fd = -1;
            } else {
                drain_fd(out_fd, result.stdout_data, kMaxStdoutBytes, true);
            }
        }
        if (err_idx >= 0 && (fds[err_idx].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))) {
            if (fds[err_idx].revents & POLLNVAL) {
                read_error = true;
                ::close(err_fd);
                err_fd = -1;
            } else {
                drain_fd(err_fd, result.stderr_data, kMaxStderrBytes, false);
            }
        }
    }

    if (out_fd >= 0) {
        ::close(out_fd);
    }
    if (err_fd >= 0) {
        ::close(err_fd);
    }

    int status = 0;
    pid_t waited = -1;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);

    if (read_error || waited != pid) {
        return result;
    }

    if (WIFEXITED(status)) {
        result.ok = true;
        result.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.signaled = true;
        result.term_signal = WTERMSIG(status);
    }
    return result;
}

inline std::string rocky_apt_classify_check_error(const RockyAptCheckOutput& exec) {
    if (!exec.ok) {
        if (exec.signaled) {
            if (exec.term_signal == SIGKILL) {
                return "check killed";
            }
            return "check signal " + std::to_string(exec.term_signal);
        }
        return "check exec failed";
    }

    if (exec.exit_code == 0) {
        return exec.overflow ? "output too large" : "invalid helper output";
    }

    switch (exec.exit_code) {
        case 124:
            return "check timed out";
        case 125:
            return "timeout failed";
        case 126:
            return "helper not executable";
        case 127:
            return "helper not found";
        case 137:
            return "check killed";
        case 2:
            return "helper usage error";
        default:
            break;
    }

    const std::string& err = exec.stderr_data;
    const auto has = [&err](const char* needle) -> bool {
        return err.find(needle) != std::string::npos;
    };

    if (has("rocky-apt: apt-get update failed")) {
        if (has("Could not resolve") || has("Temporary failure resolving")) {
            return "apt update: dns failed";
        }
        if (has("NO_PUBKEY") || has("GPG error") || has("not signed") ||
            has("EXPKEYSIG") || has("BADSIG") || has("The following signatures")) {
            return "apt update: signature failed";
        }
        if (has("Network is unreachable") || has("Could not connect") ||
            has("Connection timed out") || has("Connection refused") || has("Failed to fetch")) {
            return "apt update: network failed";
        }
        if (has("Permission denied") || has("Could not open")) {
            return "apt update: permission denied";
        }
        if (has("Read-only file system")) {
            return "apt update: read-only fs";
        }
        return "apt update failed";
    }
    if (has("rocky-apt: apt-cache policy failed")) {
        return "apt policy failed";
    }
    if (has("rocky-apt: no candidate version found")) {
        return "no update candidate";
    }
    if (has("rocky-apt: candidate version does not match canonical format")) {
        return "invalid candidate version";
    }
    if (has("rocky-apt: package ") && has(" is not installed")) {
        return "package not installed";
    }
    if (has("rocky-apt: package ") && has(" is not in installed state")) {
        return "package state error";
    }
    if (has("rocky-apt: invalid enrollment: missing keyring") ||
        has("rocky-apt: invalid enrollment: keyring is empty")) {
        return "invalid keyring";
    }
    if (has("rocky-apt: invalid enrollment:")) {
        return "invalid enrollment";
    }
    if (has("rocky-apt: directory must ") || has("rocky-apt: cannot inspect directory:") ||
        has("rocky-apt: file must ") || has("rocky-apt: cannot inspect file:")) {
        return has("/etc/apt/keyrings") ? "keyring permissions" : "enrollment permissions";
    }
    if (has("rocky-apt: usage:")) {
        return "helper usage error";
    }
    if (has("mktemp:")) {
        return "temp dir failed";
    }
    if (has("Read-only file system")) {
        return "read-only filesystem";
    }
    if (has("No space left on device")) {
        return "disk full";
    }
    if (has("Permission denied")) {
        if (has("sources.list.d")) {
            return "source list unreadable";
        }
        if (has("keyrings")) {
            return "keyring unreadable";
        }
        return "permission denied";
    }
    if (has("No such file or directory")) {
        return (has("/usr/bin/") || has("/bin/")) ? "missing system tool" : "missing file";
    }

    if (exec.exit_code > 128 && exec.exit_code < 192) {
        return "check signal " + std::to_string(exec.exit_code - 128);
    }
    return "check exit " + std::to_string(exec.exit_code);
}

}  // namespace detail

inline RockyAptResult rocky_apt_run(std::string version = {}) {
    if (version.empty()) {
        const detail::RockyAptCheckOutput exec = detail::rocky_apt_exec_check();
        if (!exec.ok) {
            return RockyAptResult{
                RockyAptResult::State::Error,
                {},
                detail::rocky_apt_classify_check_error(exec),
            };
        }

        if (exec.exit_code == 3) {
            return RockyAptResult{RockyAptResult::State::NotEnrolled, {}, {}};
        }
        if (exec.exit_code != 0 || exec.overflow) {
            return RockyAptResult{
                RockyAptResult::State::Error,
                {},
                detail::rocky_apt_classify_check_error(exec),
            };
        }

        std::string out = exec.stdout_data;
        if (!out.empty() && out.back() == '\n') {
            out.pop_back();
        }

        if (out == "CURRENT") {
            return RockyAptResult{RockyAptResult::State::Current, {}, {}};
        }

        constexpr char kAvailablePrefix[] = "AVAILABLE ";
        constexpr std::size_t kAvailablePrefixLen = sizeof(kAvailablePrefix) - 1;
        if (out.size() > kAvailablePrefixLen &&
            out.compare(0, kAvailablePrefixLen, kAvailablePrefix) == 0) {
            std::string available_version = out.substr(kAvailablePrefixLen);
            if (rocky_apt_valid_version(available_version)) {
                return RockyAptResult{
                    RockyAptResult::State::Available,
                    std::move(available_version),
                    {},
                };
            }
        }

        return RockyAptResult{
            RockyAptResult::State::Error,
            {},
            detail::rocky_apt_classify_check_error(exec),
        };
    }

    if (!rocky_apt_valid_version(version)) {
        return RockyAptResult{RockyAptResult::State::Error, {}};
    }

    std::string install_cmd =
        "/usr/bin/sudo -n -- /usr/lib/hermes-gadget/rocky-apt install ";
    install_cmd += version;
    install_cmd += " </dev/null 2>/dev/null";

    const detail::RockyAptExecOutput exec = detail::rocky_apt_exec(install_cmd);
    if (exec.ok && exec.exit_code == 0) {
        return RockyAptResult{RockyAptResult::State::Installed, std::move(version)};
    }

    return RockyAptResult{RockyAptResult::State::Error, {}};
}

}  // namespace cz
