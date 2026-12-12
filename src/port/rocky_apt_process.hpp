#pragma once

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <string>
#include <sys/wait.h>
#include <utility>

namespace cz {

struct RockyAptResult {
    enum class State { Current, Available, NotEnrolled, Error, Installed };
    State state = State::Error;
    std::string version;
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

}  // namespace detail

inline RockyAptResult rocky_apt_run(std::string version = {}) {
    if (version.empty()) {
        constexpr char kCheckCmd[] =
            "/usr/bin/timeout -k 5s 90s /usr/lib/hermes-gadget/rocky-apt check </dev/null 2>/dev/null";
        const detail::RockyAptExecOutput exec = detail::rocky_apt_exec(kCheckCmd);
        if (!exec.ok) {
            return RockyAptResult{RockyAptResult::State::Error, {}};
        }

        if (exec.exit_code == 3) {
            return RockyAptResult{RockyAptResult::State::NotEnrolled, {}};
        }
        if (exec.exit_code != 0 || exec.overflow) {
            return RockyAptResult{RockyAptResult::State::Error, {}};
        }

        std::string out = exec.stdout_data;
        if (!out.empty() && out.back() == '\n') {
            out.pop_back();
        }

        if (out == "CURRENT") {
            return RockyAptResult{RockyAptResult::State::Current, {}};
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
                };
            }
        }

        return RockyAptResult{RockyAptResult::State::Error, {}};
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
