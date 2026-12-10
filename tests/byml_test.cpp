// BYML (runtime/src/byml.cpp): what it writes reads back the same, with the key and string tables Nintendo's files
// have (sorted, each text once).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "byml.h"

using nx::byml::Node;

static int failures = 0;
#define CHECK(c) ((c) ? void() : void((std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), failures++)))

static uint32_t u32(const std::string& d, size_t at) {
    uint32_t v;
    std::memcpy(&v, d.data() + at, 4);
    return v;
}

// The texts of the table at `at`: count (u24), count + 1 offsets from the table, then the texts
static std::vector<std::string> table(const std::string& d, uint32_t at) {
    std::vector<std::string> out;
    const uint32_t n = uint8_t(d[at + 1]) | uint8_t(d[at + 2]) << 8 | uint8_t(d[at + 3]) << 16;
    for (uint32_t i = 0; i < n; i++) out.emplace_back(d.c_str() + at + u32(d, at + 4 + 4 * i));
    return out;
}

static Node sample() {
    Node list = Node::array({Node::string("System_GrowUp"), Node::string("System_DateTimeNg")});
    Node entry = Node::hash();
    entry.put("subfile", list);
    Node flow = Node::hash();
    flow.put("Continue", entry);
    flow.put("Empty", Node::array({}));
    Node root = Node::hash();
    root.put("System_GrowUp", flow);
    root.put("Count", Node::integer(-7));
    root.put("On", Node::boolean(true));
    return root;
}

static void round_trip_small() {
    const Node root = sample();
    const std::string file = nx::byml::write(root, 3);
    Node back;
    std::string why;
    CHECK(nx::byml::parse(file, back, &why));
    CHECK(why.empty());
    CHECK(back == root);
    const Node* list = back.get("System_GrowUp")->get("Continue")->get("subfile");
    CHECK(list && list->items.size() == 2 && list->items[1].text == "System_DateTimeNg");
    CHECK(back.get("Count")->type == Node::Int && int32_t(back.get("Count")->raw) == -7);
}

static void keys_sorted() {
    Node root = Node::hash();
    root.put("b", Node::string("same"));
    root.put("a", Node::array({Node::string("same"), Node::string("Z")}));
    const std::string file = nx::byml::write(root, 3);
    CHECK(file.substr(0, 2) == "YB");
    CHECK(table(file, u32(file, 4)) == (std::vector<std::string>{"a", "b"}));
    CHECK(table(file, u32(file, 8)) == (std::vector<std::string>{"Z", "same"}));
}

// The game's files are not laid out in key order (EventFlowInfoProduct.byml's root): what is read is written back where
// it was. Here b's array comes before a's.
static void keeps_layout_order() {
    const unsigned char bytes[] = {
        'Y', 'B', 3, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0x24, 0, 0, 0,                    // header: keys, no strings, root
        0xc2, 2, 0, 0, 16, 0, 0, 0, 18, 0, 0, 0, 20, 0, 0, 0, 'a', 0, 'b', 0,          // keys
        0xc1, 2, 0, 0, 0, 0, 0, 0xc0, 0x3c, 0, 0, 0, 1, 0, 0, 0xc0, 0x38, 0, 0, 0,  // root: a -> 0x3c, b -> 0x38
        0xc0, 0, 0, 0, 0xc0, 0, 0, 0};                                                 // b's array, a's array
    const std::string file(reinterpret_cast<const char*>(bytes), sizeof bytes);
    Node root;
    CHECK(nx::byml::parse(file, root));
    CHECK(root.get("a") && root.get("b") && !root.get("x"));
    CHECK(nx::byml::write(root, 3) == file);
    root.put("c", Node::array({}));  // a new value goes after the ones read
    const std::string grown = nx::byml::write(root, 3);
    Node back;
    CHECK(nx::byml::parse(grown, back) && back == root);
}

static void rejects_bad_magic() {
    std::string file = nx::byml::write(sample(), 3);
    file[0] = 'X';
    Node back;
    std::string why;
    CHECK(!nx::byml::parse(file, back, &why));
    CHECK(!why.empty());
    CHECK(!nx::byml::parse(file.substr(0, 10), back, &why));
}

int main() {
    round_trip_small();
    keys_sorted();
    keeps_layout_order();
    rejects_bad_magic();
    if (!failures) std::printf("byml: ok\n");
    return failures != 0;
}
