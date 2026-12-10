// BYML, Nintendo's binary tree format (as in EventFlow/Info/EventFlowInfoProduct.byml): read, change and write it again
// in the layout the game's files have.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nx::byml {

// The kinds this reads: containers, texts and the 32-bit values. A file with 64-bit values (0xd4-0xd6) or paths is
// refused with a reason; none of the files we change has them.
struct Node {
    enum Type : uint8_t { String = 0xa0, Array = 0xc0, Hash = 0xc1, Bool = 0xd0, Int = 0xd1, Float = 0xd2, UInt = 0xd3,
                          Null = 0xff };
    Type type = Null;
    std::string text;                                // String
    uint32_t raw = 0;                                // Bool, Int, Float, UInt: the value's bits
    std::vector<Node> items;                         // Array
    std::vector<std::pair<std::string, Node>> entries;  // Hash, sorted by key (byte order), as in the file
    // Where a container was in the file it was read from: written back in that order, as the game's files are not laid
    // out in key order. 0 for one added since, written after those.
    uint32_t at = 0;

    static Node string(std::string s);
    static Node array(std::vector<Node> items);
    static Node hash();
    static Node boolean(bool b);
    static Node integer(int32_t v);

    const Node* get(std::string_view key) const;  // a Hash's value, or null
    Node* get(std::string_view key);
    Node& put(std::string key, Node value);  // a Hash's value set (added in key order, or replaced)

    bool operator==(const Node& o) const {  // the content, not where it was
        return type == o.type && text == o.text && raw == o.raw && items == o.items && entries == o.entries;
    }
};

bool parse(std::string_view file, Node& root, std::string* why = nullptr);  // little endian, version 2 to 4
std::string write(const Node& root, uint16_t version);                     // little endian

}  // namespace nx::byml
