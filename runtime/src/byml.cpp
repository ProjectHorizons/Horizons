// BYML (byml.h). The layout written is the one the game's files have, so that the game's
// EventFlow/Info/EventFlowInfoProduct.byml reads and writes back to the same bytes (tests/byml_dump_test.cpp): a 16-byte
// header, the key table, the string table, then each container followed by its containers, depth first.
#include "byml.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

namespace nx::byml {

Node Node::string(std::string s) {
    Node n;
    n.type = String;
    n.text = std::move(s);
    return n;
}

Node Node::array(std::vector<Node> items) {
    Node n;
    n.type = Array;
    n.items = std::move(items);
    return n;
}

Node Node::hash() {
    Node n;
    n.type = Hash;
    return n;
}

Node Node::boolean(bool b) {
    Node n;
    n.type = Bool;
    n.raw = b;
    return n;
}

Node Node::integer(int32_t v) {
    Node n;
    n.type = Int;
    n.raw = uint32_t(v);
    return n;
}

const Node* Node::get(std::string_view key) const {
    auto it = std::lower_bound(entries.begin(), entries.end(), key,
                               [](const auto& e, std::string_view k) { return std::string_view(e.first) < k; });
    return it != entries.end() && it->first == key ? &it->second : nullptr;
}

Node* Node::get(std::string_view key) { return const_cast<Node*>(std::as_const(*this).get(key)); }

Node& Node::put(std::string key, Node value) {
    auto it = std::lower_bound(entries.begin(), entries.end(), key,
                               [](const auto& e, const std::string& k) { return e.first < k; });
    if (it != entries.end() && it->first == key) it->second = std::move(value);
    else it = entries.insert(it, {std::move(key), std::move(value)});
    return it->second;
}

namespace {

constexpr int kDeepest = 64;  // containers inside containers; the game's files go a few deep

struct Reader {
    std::string_view d;
    std::vector<std::string> keys, strings;
    std::string why;

    bool fail(const char* what, size_t at) {
        char b[96];
        std::snprintf(b, sizeof b, "%s at 0x%zx", what, at);
        why = b;
        return false;
    }
    bool has(size_t at, size_t n) const { return at <= d.size() && n <= d.size() - at; }
    uint32_t u32(size_t at) const {
        uint32_t v;
        std::memcpy(&v, d.data() + at, 4);
        return v;
    }
    uint32_t u24(size_t at) const { return uint8_t(d[at]) | uint8_t(d[at + 1]) << 8 | uint8_t(d[at + 2]) << 16; }

    bool table(uint32_t at, std::vector<std::string>& out) {
        if (!at) return true;
        if (!has(at, 4) || uint8_t(d[at]) != 0xc2) return fail("not a string table", at);
        const uint32_t n = u24(at + 1);
        if (!has(at + 4, (size_t(n) + 1) * 4)) return fail("string table past the end", at);
        for (uint32_t i = 0; i < n; i++) {
            const size_t from = size_t(at) + u32(at + 4 + 4 * i), to = d.find('\0', from);
            if (from >= d.size() || to == std::string_view::npos) return fail("string past the end", at);
            out.emplace_back(d.substr(from, to - from));
        }
        return true;
    }

    bool value(uint8_t type, uint32_t v, Node& out, int depth, size_t at) {
        out.type = Node::Type(type);
        switch (type) {
        case Node::String:
            if (v >= strings.size()) return fail("string index out of the table", at);
            out.text = strings[v];
            return true;
        case Node::Array:
        case Node::Hash: return node(v, out, depth + 1);
        case Node::Bool:
        case Node::Int:
        case Node::Float:
        case Node::UInt: out.raw = v; return true;
        case Node::Null: return true;
        default: return fail("a kind of value this does not read", at);
        }
    }

    bool node(uint32_t at, Node& out, int depth) {
        if (depth > kDeepest) return fail("containers nested too deep", at);
        if (!has(at, 4)) return fail("container past the end", at);
        const uint8_t type = uint8_t(d[at]);
        const uint32_t n = u24(at + 1);
        out.type = Node::Type(type);
        out.at = at;
        if (type == Node::Array) {
            const size_t values = size_t(at) + 4 + ((size_t(n) + 3) & ~size_t(3));
            if (!has(at + 4, n) || !has(values, size_t(n) * 4)) return fail("array past the end", at);
            out.items.resize(n);
            for (uint32_t i = 0; i < n; i++)
                if (!value(uint8_t(d[at + 4 + i]), u32(values + 4 * i), out.items[i], depth, at)) return false;
            return true;
        }
        if (type != Node::Hash) return fail("not a container", at);
        if (!has(at + 4, size_t(n) * 8)) return fail("hash past the end", at);
        out.entries.resize(n);
        for (uint32_t i = 0; i < n; i++) {
            const size_t e = size_t(at) + 4 + 8 * size_t(i);
            const uint32_t key = u24(e);
            if (key >= keys.size()) return fail("key index out of the table", e);
            out.entries[i].first = keys[key];
            if (!value(uint8_t(d[e + 3]), u32(e + 4), out.entries[i].second, depth, e)) return false;
        }
        return true;
    }
};

struct Writer {
    std::string out;
    std::vector<std::string> keys, strings;

    static void collect(const Node& n, std::set<std::string>& keys, std::set<std::string>& strings) {
        if (n.type == Node::String) strings.insert(n.text);
        for (const Node& item : n.items) collect(item, keys, strings);
        for (const auto& [key, value] : n.entries) {
            keys.insert(key);
            collect(value, keys, strings);
        }
    }

    void put32(size_t at, uint32_t v) { std::memcpy(out.data() + at, &v, 4); }
    void put24(size_t at, uint32_t v) {
        out[at] = char(v), out[at + 1] = char(v >> 8), out[at + 2] = char(v >> 16);
    }
    static uint32_t index(const std::vector<std::string>& sorted, const std::string& s) {
        return uint32_t(std::lower_bound(sorted.begin(), sorted.end(), s) - sorted.begin());
    }

    uint32_t table(const std::vector<std::string>& items) {
        if (items.empty()) return 0;
        const size_t at = out.size(), head = 4 + 4 * (items.size() + 1);
        out.resize(at + head);
        out[at] = char(0xc2);
        put24(at + 1, uint32_t(items.size()));
        for (size_t i = 0; i < items.size(); i++) {
            put32(at + 4 + 4 * i, uint32_t(out.size() - at));
            out += items[i];
            out += '\0';
        }
        put32(at + 4 + 4 * items.size(), uint32_t(out.size() - at));
        out.resize((out.size() + 3) & ~size_t(3));
        return uint32_t(at);
    }

    static bool is_container(const Node& n) { return n.type == Node::Array || n.type == Node::Hash; }

    // A container, then the containers it holds (each with its own), in the order they were read: depth first
    uint32_t container(const Node& n) {
        const size_t at = out.size();
        std::vector<std::pair<const Node*, size_t>> held;  // a container held, and where its offset goes
        auto put = [&](const Node& item, size_t value) {
            if (is_container(item)) held.emplace_back(&item, value);
            else put32(value, item.type == Node::String ? index(strings, item.text) : item.raw);
        };
        if (n.type == Node::Hash) {
            out.resize(at + 4 + 8 * n.entries.size());
            out[at] = char(Node::Hash);
            put24(at + 1, uint32_t(n.entries.size()));
            for (size_t i = 0; i < n.entries.size(); i++) {
                const size_t e = at + 4 + 8 * i;
                const auto& [key, item] = n.entries[i];
                put24(e, index(keys, key));
                out[e + 3] = char(item.type);
                put(item, e + 4);
            }
        } else {
            const size_t count = n.items.size(), values = at + 4 + ((count + 3) & ~size_t(3));
            out.resize(values + 4 * count);
            out[at] = char(Node::Array);
            put24(at + 1, uint32_t(count));
            for (size_t i = 0; i < count; i++) {
                out[at + 4 + i] = char(n.items[i].type);
                put(n.items[i], values + 4 * i);
            }
        }
        std::stable_sort(held.begin(), held.end(), [](const auto& a, const auto& b) {
            return (a.first->at ? a.first->at : UINT32_MAX) < (b.first->at ? b.first->at : UINT32_MAX);
        });
        for (const auto& [item, value] : held) {
            const uint32_t where = container(*item);
            put32(value, where);
        }
        return uint32_t(at);
    }
};

}  // namespace

bool parse(std::string_view file, Node& root, std::string* why) {
    Reader r{file};
    bool ok = false;
    if (!r.has(0, 16) || file.substr(0, 2) != "YB") r.fail("not a little-endian BYML file", 0);
    else if (uint16_t version = uint16_t(r.u32(0) >> 16); version < 2 || version > 4) r.fail("a BYML version other than 2-4", 2);
    else ok = r.table(r.u32(4), r.keys) && r.table(r.u32(8), r.strings) && r.node(r.u32(12), root = Node{}, 0);
    if (why) *why = ok ? std::string() : r.why;
    return ok;
}

std::string write(const Node& root, uint16_t version) {
    if (root.type != Node::Hash && root.type != Node::Array) return {};
    Writer w;
    std::set<std::string> keys, strings;
    Writer::collect(root, keys, strings);
    w.keys.assign(keys.begin(), keys.end());
    w.strings.assign(strings.begin(), strings.end());
    w.out.assign(16, '\0');
    w.out[0] = 'Y', w.out[1] = 'B', w.out[2] = char(version), w.out[3] = char(version >> 8);
    w.put32(4, w.table(w.keys));
    w.put32(8, w.table(w.strings));
    w.put32(12, w.container(root));
    return w.out;
}

}  // namespace nx::byml
