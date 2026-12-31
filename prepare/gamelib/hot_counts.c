// In a windows-x64 game library made with NX_GL_COUNT=1 (gamelib.cpp): writes how often each branch of the hot functions
// was taken to the file NX_COUNTS_OUT every 10 s, for tools/profile/hot_profile.py. Stands in for clang's profile runtime,
// which zig does not carry.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

// The compiler puts its records and counters into .lprfd$M and .lprfc$M: these lie before and after them.
#define SECTION(name, var) __attribute__((section(name), used)) static uint64_t var = 0
SECTION(".lprfd$A", records_begin);
SECTION(".lprfd$Z", records_end);
SECTION(".lprfc$A", counters_begin);
SECTION(".lprfc$Z", counters_end);
int __llvm_profile_runtime = 0;

static void put(FILE* f, const uint64_t* from, const uint64_t* to) {
    const uint64_t head[2] = {(uint64_t)from, (uint64_t)((const char*)to - (const char*)from)};  // address, bytes
    fwrite(head, sizeof head, 1, f);
    fwrite(from, 1, head[1], f);
}

static DWORD WINAPI writer(void* path) {
    char part[1024];
    snprintf(part, sizeof part, "%s.part", (const char*)path);
    for (;;) {
        Sleep(10000);
        FILE* f = fopen(part, "wb");
        if (!f) return 0;
        put(f, &records_begin, &records_end);
        put(f, &counters_begin, &counters_end);
        fclose(f);
        MoveFileExA(part, (const char*)path, MOVEFILE_REPLACE_EXISTING);
    }
}

__attribute__((constructor)) static void start(void) {
    char* path = getenv("NX_COUNTS_OUT");
    if (path) CloseHandle(CreateThread(0, 0, writer, path, 0, 0));
}
