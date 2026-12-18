#ifndef PHENEX_LOG_HPP
#define PHENEX_LOG_HPP

#include <cstdio>
#include <mutex>
#include <string_view>

namespace phenex {

inline void log_line(std::string_view line) {
    static std::mutex mutex;
    const std::scoped_lock lock(mutex);
    (void)std::fwrite(line.data(), 1, line.size(), stderr);
    (void)std::fputc('\n', stderr);
    (void)std::fflush(stderr);
}

}  // namespace phenex

#endif
