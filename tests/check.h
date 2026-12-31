// The tests' check: a failed one prints its line and the test goes on. main ends with `return failures != 0;`.
#pragma once

#include <cstdio>

inline int failures = 0;

#define CHECK(...) \
    ((__VA_ARGS__) ? void() : void((std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__), failures++)))
