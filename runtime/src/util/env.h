// The NX_ switches: environment variables, which config.ini's keys become too (config.cpp).
#pragma once

#include <cstdlib>

namespace nx {

// Off unless it starts with 1, or, with `fallback` true, on unless it starts with 0.
inline bool env_on(const char* name, bool fallback = false) {
    const char* e = std::getenv(name);
    return e && *e == (fallback ? '0' : '1') ? !fallback : fallback;
}

// `fallback` when it is unset or empty; 0 when it is no number.
inline int env_int(const char* name, int fallback = 0) {
    const char* e = std::getenv(name);
    return e && *e ? std::atoi(e) : fallback;
}

inline unsigned long long env_u64(const char* name, unsigned long long fallback = 0, int base = 10) {
    const char* e = std::getenv(name);
    return e && *e ? std::strtoull(e, nullptr, base) : fallback;
}

inline double env_double(const char* name, double fallback = 0) {
    const char* e = std::getenv(name);
    return e && *e ? std::atof(e) : fallback;
}

}  // namespace nx
