// The game's state machines (modkit/tools/harvest_states.py, ported) and vtables, and the hooks-file addresses named
// after them, so a line can follow its function to another build of main instead of its offset:
//   states <initialize> <setName>      where StateMachine::initialize and setName are (once per hooks file)
//   @[other/]state.role[+offset] ...   the role (enter, update or exit) function of the state named so, in each machine
//                                      that has it (and a state named other): one function in all, a direct pointer
//   %class.slot[+offset] ...           the function in that slot of each vtable named class (one of its first 24 slots
//                                      is a function of up to 6 instructions that returns the name): one in all
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "analysis.h"

namespace rc {

struct StateMachine {
    uint64_t maker = 0, at = 0;  // the function that makes it, its address in what that function gets (as harvest_states)
    struct State {
        std::string name;
        uint64_t object = 0;
        std::pair<uint64_t, uint64_t> functions[3];  // enter, update, exit: a pointer to member (pointer, adjustment)
    };
    std::map<uint32_t, State> states;
};

std::vector<StateMachine> harvest_states(const Module& m, uint64_t initialize, uint64_t set_name);

// A run of slots that hold pointers into the text (no RTTI in the game: a vtable from its address point), and the class
// names functions in its first 24 slots return
struct Vtable {
    uint64_t at = 0;
    std::vector<uint64_t> slots;
    std::set<std::string> names;
};
std::vector<Vtable> harvest_vtables(const Module& m);
std::string vtables_text(const std::vector<Vtable>& vtables);  // a line per named vtable: address, names, slots

// harvest_states.py's listing: a line per machine
std::string states_text(const std::vector<StateMachine>& machines);

// The hooks text with its `states` line taken out and each `@` or `%` address replaced by its offset; harvest and
// vtables: the machines and the vtables, each asked for once if a line names one (harvest: initialize, setName).
// Throws std::runtime_error on a name that is not one function. an: the functions, which an address with an offset
// must stay in (nullptr: not checked). named: each name and what it resolved to, for the runtime (nx::NamedOffset).
std::string resolve_names(const std::string& hooks, const Analysis* an,
                          const std::function<std::vector<StateMachine>(uint64_t, uint64_t)>& harvest,
                          const std::function<std::vector<Vtable>()>& vtables,
                          std::vector<std::pair<std::string, uint64_t>>* named = nullptr);

}  // namespace rc
