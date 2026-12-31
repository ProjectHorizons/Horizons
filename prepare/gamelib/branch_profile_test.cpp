// The branch profile clang reads (branch_profile.h): the MD5 of names against known ones, and a small profile against
// the one llvm-profdata read back right ("branch_profile_test <file>" writes it: llvm-profdata show --all-functions
// --counts <file>).
#include "branch_profile.h"

#include <cstdio>
#include <fstream>

#include "util/sha256.h"

static const char* const kKnownProfile = "45e61294da8c257a542a80c180d54c495b5d2278575dfb7367fd22cd22a34fdf";

int main(int argc, char** argv) {
    std::string digits;
    while (digits.size() < 80) digits += "1234567890";
    if (gl::profile::name_id("abc") != 0xb04fd23c98500190 || gl::profile::name_id(digits) != 0x55c9e32ba2f4ed57)
        return std::puts("FAIL: name_id"), 1;

    std::vector<gl::CountedFunction> functions;
    for (uint64_t i = 0; i < 100; i++) functions.push_back({"f" + std::to_string(i), i * 0x123456789, {i * i, i, 0, 1000 - i}});
    const std::string profile = gl::indexed_profile(functions);
    if (argc > 1) std::ofstream(argv[1], std::ios::binary) << profile;
    nx::Sha256 sha;
    sha.update(profile.data(), profile.size());
    if (const std::string is = sha.hex(); is != kKnownProfile) return std::printf("FAIL: the profile is %s\n", is.c_str()), 1;
    return 0;
}
