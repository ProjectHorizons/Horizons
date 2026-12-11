// The online flows' info entries (runtime/src/online_flows.cpp): PH_Online is added to the game's flow info table with
// JoinFromTitle calling what System_GrowUp/Continue calls, and nothing else in the table changes.
#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>

#include "byml.h"
#include "online_flows.h"

using nx::byml::Node;

namespace nx {
void log(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    std::vprintf(fmt, a);
    va_end(a);
    std::printf("\n");
}
void add_virtual_file(const std::string&, std::string) {}
std::string read_game_file(const std::string&) { return {}; }
void grew(std::map<std::string, int64_t>&, const std::string&, size_t, size_t) {}
}  // namespace nx

static int failures = 0;
#define CHECK(c) ((c) ? void() : void((std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), failures++)))

static Node subfiles(std::initializer_list<const char*> names) {
    std::vector<Node> list;
    for (const char* name : names) list.push_back(Node::string(name));
    Node entry = Node::hash();
    entry.put("subfile", Node::array(std::move(list)));
    return entry;
}

static Node table() {
    Node growup = Node::hash();
    growup.put("Continue", subfiles({"A", "B"}));
    growup.put("AfterNet", subfiles({"C"}));
    Node other = Node::hash();
    other.put("X", subfiles({}));
    Node root = Node::hash();
    root.put("System_GrowUp", growup);
    root.put("Other", other);
    return root;
}

static std::vector<std::string> names(const Node* entry) {
    std::vector<std::string> out;
    if (const Node* list = entry ? entry->get("subfile") : nullptr)
        for (const Node& item : list->items) out.push_back(item.text);
    return out;
}

static void adds_entries() {
    Node out;
    CHECK(nx::byml::parse(nx::add_online_flow_info(nx::byml::write(table(), 3)), out));
    const Node* flow = out.get("PH_Online");
    CHECK(flow && flow->entries.size() == 3);
    if (!flow) return;
    using V = std::vector<std::string>;
    CHECK(names(flow->get("JoinFromIsland")) == V{"System_ServerRegistration"});
    CHECK(names(flow->get("OpenGate")) == V{"System_ServerRegistration"});
    CHECK(names(flow->get("JoinFromTitle")) == (V{"System_GrowUp", "A", "B", "System_ServerRegistration"}));
}

static void keeps_others() {
    Node out;
    CHECK(nx::byml::parse(nx::add_online_flow_info(nx::byml::write(table(), 3)), out));
    out.entries.erase(out.entries.begin() + 1);  // PH_Online, between Other and System_GrowUp
    CHECK(out == table());
}

static void idempotent() {
    const std::string once = nx::add_online_flow_info(nx::byml::write(table(), 3));
    CHECK(!once.empty());
    CHECK(nx::add_online_flow_info(once).empty());
}

static void needs_continue() {
    Node root = table();
    root.get("System_GrowUp")->entries.clear();
    CHECK(nx::add_online_flow_info(nx::byml::write(root, 3)).empty());
    CHECK(nx::add_online_flow_info("not a table").empty());
}

int main() {
    adds_entries();
    keeps_others();
    idempotent();
    needs_continue();
    if (!failures) std::printf("online_flows: ok\n");
    return failures != 0;
}
