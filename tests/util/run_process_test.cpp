// runtime/src/util/run_process.cpp: exit codes and arguments, with this program as the child.
#include "util/run_process.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    if (argc == 3 && !std::strcmp(argv[1], "exit")) return std::atoi(argv[2]);
    if (argc == 4 && !std::strcmp(argv[1], "args"))
        return !std::strcmp(argv[2], "two words %PATH%") && !std::strcmp(argv[3], "a \"quote\"") ? 0 : 1;
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) failed++, std::printf("FAILED: %s\n", what);
    };
    check(nx::run_process({argv[0], "exit", "0"}) == 0, "exit code 0");
    check(nx::run_process({argv[0], "exit", "7"}) == 7, "exit code 7");
    check(nx::run_process({argv[0], "args", "two words %PATH%", "a \"quote\""}) == 0, "arguments arrive unchanged");
    check(nx::run_process({"nx-no-such-program"}) == -1, "a program that is not there");
    if (!failed) std::printf("ok\n");
    return failed != 0;
}
