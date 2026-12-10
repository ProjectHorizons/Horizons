// byml_dump_test <romfs>: the game's EventFlow/Info/EventFlowInfoProduct.byml, read and written again, is the same bytes
// (runtime/src/byml.cpp keeps Nintendo's layout). Needs a game dump: built, not run by ctest.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "byml.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: byml_dump_test <romfs folder>\n");
        return 2;
    }
    std::ifstream f(std::string(argv[1]) + "/EventFlow/Info/EventFlowInfoProduct.byml", std::ios::binary);
    const std::string file((std::istreambuf_iterator<char>(f)), {});
    nx::byml::Node root;
    std::string why;
    if (file.empty() || !nx::byml::parse(file, root, &why)) {
        std::printf("FAIL: can't read the table (%s)\n", why.c_str());
        return 1;
    }
    const std::string again = nx::byml::write(root, uint16_t(uint8_t(file[2]) | uint8_t(file[3]) << 8));
    if (again != file) {
        std::printf("FAIL: written again it differs (%zu -> %zu bytes)\n", file.size(), again.size());
        return 1;
    }
    std::printf("byml_dump: ok (%zu bytes)\n", file.size());
    return 0;
}
