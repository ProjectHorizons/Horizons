// Our online flows (online_flows.h). A flow's `run` into another file needs that file in its entry's subfile list
// (the spike's join without it failed to find System_ServerRegistration): JoinFromTitle runs what
// System_GrowUp/Continue does, so it gets that entry's list as the game has it, plus the files it calls itself.
#include "online_flows.h"

#include <algorithm>
#include <atomic>

#include <nx/runtime.h>

#include "byml.h"
#include "nookkit.h"

namespace nx {

namespace {

#include "online_flow.inc"

constexpr const char* kFlow = "EventFlow/PH_Online.bfevfl";
constexpr const char* kInfo = "EventFlow/Info/EventFlowInfoProduct.byml";
std::atomic<bool> g_served{false};

byml::Node subfiles(const std::vector<std::string>& names) {
    std::vector<byml::Node> list;
    for (const std::string& name : names) list.push_back(byml::Node::string(name));
    byml::Node entry = byml::Node::hash();
    entry.put("subfile", byml::Node::array(std::move(list)));
    return entry;
}

}  // namespace

std::string add_online_flow_info(std::string_view info_table) {
    byml::Node root;
    if (!byml::parse(info_table, root) || root.type != byml::Node::Hash || root.get("PH_Online")) return {};
    const byml::Node* growup = root.get("System_GrowUp");
    const byml::Node* cont = growup ? growup->get("Continue") : nullptr;
    const byml::Node* list = cont ? cont->get("subfile") : nullptr;
    if (!list || list->type != byml::Node::Array) return {};

    std::vector<std::string> title{"System_GrowUp"};
    for (const byml::Node& item : list->items)
        if (item.type == byml::Node::String) title.push_back(item.text);
    if (std::find(title.begin(), title.end(), "System_ServerRegistration") == title.end())
        title.push_back("System_ServerRegistration");

    byml::Node flow = byml::Node::hash();
    flow.put("JoinFromIsland", subfiles({"System_ServerRegistration"}));
    flow.put("JoinFromTitle", subfiles(title));
    flow.put("OpenGate", subfiles({"System_ServerRegistration"}));
    root.put("PH_Online", std::move(flow));
    return byml::write(root, uint16_t(uint8_t(info_table[2]) | uint8_t(info_table[3]) << 8));
}

void install_online_flows(std::map<std::string, int64_t>& growth) {
    const std::string table = read_game_file(kInfo);
    std::string patched = add_online_flow_info(table);
    if (patched.empty()) {
        log("online: %s can't take our flows' entries: joining and opening the gate from Discord are off", kInfo);
        return;
    }
    grew(growth, kInfo, table.size(), patched.size());
    add_virtual_file(kInfo, std::move(patched));
    add_virtual_file(kFlow, std::string(reinterpret_cast<const char*>(kOnlineFlow), sizeof kOnlineFlow));
    g_served = true;
    log("online: serving %s and its entries in %s", kFlow, kInfo);
}

bool online_flows_served() { return g_served; }

}  // namespace nx
