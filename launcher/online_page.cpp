// The Online page: Rustendo and local play over the network (ldn_mitm's protocol), as F1's.
#include "ui/settings_catalog.h"
#include "launcher.h"
#include "pages.h"
#include "rows.h"
#include "net/ldn_lan.h"
#include "net/ldn_room.h"
#include "net/rustendo.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "imgui.h"

#include "ui/i18n.h"
#include "ui/theme.h"

namespace launcher {

// ---- online: Rustendo and local play over the network (ldn_mitm's protocol), as F1's Online page -----------------

using nx::ui::Setting;
using nx::ui::SettingsPage;

bool g_friends_view = false;  // the Online tab shows the friends and requests instead of its rows (F1's Friends view)

namespace {

// Rustendo: the account (browser sign-in); signed out, under it the live server or a custom one (domain + IP), as
// the settings screen's Online page.
void online_server_rows() {
    nx::rustendo::set_data_root(g_build.data);
    nx::rustendo::set_mode_override("rustendo");
    bool custom = g_game_ini.get("online.rustendo.custom", "0") == "1";
    nx::rustendo::set_api_override(g_game_ini.get("online.rustendo_api", ""));
    nx::rustendo::set_custom_override(custom);
    const BuildContents& c = contents();  // cached: not a scan of the game folder every frame
    if (!c.version.empty()) nx::rustendo::set_game_version(c.version);
    static double account_read = -1.0;  // the account file again once a second (a sign-in elsewhere shows up)
    if (const double now = ImGui::GetTime(); account_read < 0.0 || now - account_read >= 1.0)
        account_read = now, nx::rustendo::load_account();
    const auto acc = nx::rustendo::account();
    HeadingEnd end;
    if (acc.signed_in) end.text = acc.username;
    else if (nx::rustendo::version_ok_for_online()) end.button = tr("launcher.online.sign_in"), end.enabled = !nx::rustendo::sign_in_busy();
    if (section_line(tr("online.section.rustendo"), end)) nx::rustendo::sign_in_start();
    if (!nx::rustendo::version_ok_for_online()) {
        text_small(tr("online.rustendo.need_303"));
        return;
    }
    const char* requirements = tr("online.rustendo.requirements");
    const std::string error = nx::rustendo::last_error();
    if (acc.signed_in) {
        std::string desc = trf("online.rustendo.signed_in", acc.username);
        if (!acc.friend_code.empty()) desc += "\n" + trf("online.rustendo.friend_code", acc.friend_code);
        desc += std::string("\n") + requirements;
        if (!error.empty()) desc += "\n" + error;
        if (button_row(tr("online.rustendo.account"), desc.c_str(), tr("online.rustendo.sign_out"))) {
            nx::rustendo::sign_out();
            toast(tr("online.rustendo.sign_out"));
            return;
        }
        // Friends, as F1's: how many are online and the requests waiting, and their view
        const nx::rustendo::FriendLists lists = nx::rustendo::friend_lists_cached();
        int online = 0;
        for (const auto& f : lists.friends) online += f.status != 0;
        std::string fdesc = trf("online.friends.desc", std::to_string(online));
        if (!lists.incoming.empty())
            fdesc += "\n" + trf("online.friends.desc.requests", std::to_string(lists.incoming.size()));
        if (button_row(tr("online.friends"), fdesc.c_str(), tr("online.friends.open"))) g_friends_view = true;
        return;
    }
    if (!error.empty()) words(error.c_str(), kDanger);
    text_small(nx::rustendo::sign_in_busy() ? tr("online.rustendo.signing_in") : requirements);
    space(8);
    if (on_off_row(tr("online.rustendo.custom"), nullptr, &custom))
        save_game_ini("online.rustendo.custom", custom ? "1" : "0");
    if (!custom) return;
    static char api[160] = {}, ip[96] = {}, nat[96] = {};
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        std::snprintf(api, sizeof api, "%s", nx::rustendo::api().c_str());
        std::snprintf(ip, sizeof ip, "%s", g_game_ini.get("online.rustendo.server", "").c_str());
        std::snprintf(nat, sizeof nat, "%s", g_game_ini.get("online.rustendo.nat", "").c_str());
    }
    field_row(tr("online.rustendo.api"), tr("online.rustendo.api.desc"), "##rustendo_api", "online.rustendo_api", api,
              sizeof api);
    field_row(tr("online.rustendo.server"), tr("online.rustendo.server.desc"), "##rustendo_server",
              "online.rustendo.server", ip, sizeof ip);
    field_row(tr("online.rustendo.nat"), tr("online.rustendo.nat.desc"), "##rustendo_nat", "online.rustendo.nat", nat,
              sizeof nat);
}

// A friend as a row: the name, and at the right `state` or the request's Accept and Decline.
void friend_row(const nx::rustendo::Friend& f, const std::string& state, bool request) {
    ImGui::PushID(int(f.pid));
    setting_line(f.name.c_str(), nullptr, [&](float w, float h, bool) {
        if (!request) {
            nx::ui::hz_value(ImGui::GetCursorScreenPos(), w, h, state.c_str(), kInkSoft, false, g_scale, g_fonts);
            ImGui::Dummy(ImVec2(w, h));
            return false;
        }
        const float half = (w - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        const uint64_t pid = f.pid;
        const bool idle = !nx::ui::friend_action_busy();
        if (button(tr("online.friends.accept"), kMint, idle, half))
            nx::ui::friend_action([pid](std::string& m) { return nx::rustendo::answer_friend_request(pid, true, m); },
                                  "online.friends.accepted");
        bool focused = nav_focused();
        ImGui::SameLine();
        if (button(tr("online.friends.decline"), kWhite, idle, half))
            nx::ui::friend_action([pid](std::string& m) { return nx::rustendo::answer_friend_request(pid, false, m); },
                                  "online.friends.declined");
        return focused || nav_focused();
    });
    ImGui::PopID();
}

// F1's Friends view: a request sent by friend code, the requests waiting both ways, then the friends, online first.
void friends_rows() {
    const auto acc = nx::rustendo::account();
    if (!acc.signed_in) return void(g_friends_view = false);
    if (button_row(tr("online.friends.back"), nullptr, tr("online.friends.back"))) return void(g_friends_view = false);
    const std::string add_desc = trf("online.friends.add.desc", acc.friend_code.empty() ? "-" : acc.friend_code);
    static char code[40] = {};
    setting_line(tr("online.friends.add"), add_desc.c_str(), [&](float w, float, bool) {
        const char* send = tr("online.friends.send");
        const float send_w = button_width(send);
        ImGui::SetNextItemWidth(w - send_w - ImGui::GetStyle().ItemSpacing.x);
        nx::ui::hz_next_input("##friend_code");
        ImGui::InputTextWithHint("##friend_code", "SW-0000-0000-0000", code, sizeof code);
        nav_item();
        bool focused = ImGui::IsItemFocused();
        ImGui::SameLine();
        if (button(send, kMint, code[0] && !nx::ui::friend_action_busy(), send_w)) {
            const std::string c = code;
            nx::ui::friend_action([c](std::string& m) { return nx::rustendo::send_friend_request(c, m); },
                                  "online.friends.sent");
            code[0] = 0;
        }
        return focused || nav_focused();
    });
    if (const std::string note = nx::ui::friend_action_note(); !note.empty()) words(note.c_str());
    const nx::rustendo::FriendLists lists = nx::rustendo::friend_lists_cached();
    if (!lists.loaded) return text_small(tr("online.friends.loading"));
    if (!lists.incoming.empty()) {
        section_line(tr("online.friends.incoming"));
        for (const auto& f : lists.incoming) friend_row(f, "", true);
    }
    if (!lists.outgoing.empty()) {
        section_line(tr("online.friends.outgoing"));
        for (const auto& f : lists.outgoing) friend_row(f, tr("online.friends.pending"), false);
    }
    section_line(tr("online.friends.list"));
    if (lists.friends.empty()) text_small(tr("online.friends.none"));
    std::vector<nx::rustendo::Friend> sorted = lists.friends;  // online first, then by name
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        if ((a.status != 0) != (b.status != 0)) return a.status != 0;
        return a.name < b.name;
    });
    for (const auto& f : sorted) friend_row(f, nx::ui::friend_state(f), false);
}

}  // namespace

void page_online() {
    settings_title(g_friends_view ? "online.friends" : "tab.online");
    if (g_friends_view) return friends_rows();
    draw_settings(SettingsPage::Online, [](const Setting& s) {
        const std::string name = s.key;
        if (name == "mode") {
            std::string mode = g_game_ini.get("online.mode", "rustendo");
            if (mode != "local") mode = "rustendo";  // a former "nextendo" too (rustendo_client.cpp mode())
            const Choices modes = {{"rustendo", tr("online.mode.rustendo")}, {"local", tr("online.mode.local")}};
            choice_row(tr(s.label), tr(s.desc), mode, modes, [](const std::string& v) { store_setting("online.mode", v); });
        } else if (name == "rustendo") {
            online_server_rows();
        } else if (name == "room") {
            const auto text_line = [](const char* key, const char* desc, ImGuiInputTextFlags flags,
                                      const char* fallback = "") {
                static std::map<std::string, std::string> loaded;  // each field's text, from the file once
                const auto it = loaded.try_emplace(key, g_game_ini.get(key, fallback)).first;
                setting_line(tr(key), desc, [&](float w, float, bool) {
                    char buf[128];
                    std::snprintf(buf, sizeof buf, "%s", it->second.c_str());
                    const std::string id = std::string("##") + key;
                    ImGui::SetNextItemWidth(w);
                    nx::ui::hz_next_input(id.c_str());
                    if (ImGui::InputText(id.c_str(), buf, sizeof buf, flags)) save_game_ini(key, it->second = buf);
                    nav_item();
                    return ImGui::IsItemFocused();
                });
            };
            text_line("online.room", tr("online.room.desc"), 0);
            if (g_game_ini.get("online.room").empty()) return;
            text_line("online.room_port", nullptr, ImGuiInputTextFlags_CharsDecimal,
                      std::to_string(nx::kRoomDefaultPort).c_str());
            const std::string room_name = g_game_ini.get("online.room_name");
            text_line("online.room_name", tr("online.room_name.desc"), 0);
            if (!room_name.empty() && !nx::room_nickname_valid(room_name))
                words(tr("online.room.error.name_invalid"), kDanger);
            text_line("online.room_password", nullptr, ImGuiInputTextFlags_Password);
            // The launcher holds no connection for the game (it joins when started, or from F1's Join): Test joins and
            // leaves at once, to check the settings.
            const nx::RoomStatus test = nx::room_test_result();
            setting_line(tr("online.room.test"), tr("online.room.test.desc"), [&](float w, float, bool) {
                const bool busy = test.state == nx::RoomState::Joining;
                if (button(tr(busy ? "online.room.joining" : "online.room.test.button"), kMint, !busy, w)) {
                    const std::string port = g_game_ini.get("online.room_port", std::to_string(nx::kRoomDefaultPort));
                    nx::room_test_start(g_game_ini.get("online.room"), std::atoi(port.c_str()),
                                        g_game_ini.get("online.room_name"), g_game_ini.get("online.room_password"));
                }
                return nav_focused();
            });
            if (test.state != nx::RoomState::Off) {
                std::string arg;
                const char* key = nx::room_status_key(test, arg);
                words(trf(test.state == nx::RoomState::Joined ? "online.room.test.ok" : key, arg).c_str());
            }
        } else if (name == "local_enabled") {
            bool on = g_game_ini.get("online.enabled", "0") == "1";
            if (on_off_row(tr(s.label), tr(s.desc), &on)) store_setting("online.enabled", on ? "1" : "0");
        } else if (name == "local") {
            if (static const std::string address = nx::ip_text(nx::local_address()); !address.empty()) {
                static bool shown = false;
                // The address in the row itself, as F1's: the footer shows the explanation only while the row is lit.
                setting_line(tr("online.address"), tr("online.address.desc"), [&](float w, float, bool) {
                    const char* dots = "\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2";
                    const char* text = shown ? address.c_str() : dots;
                    const float sp = ImGui::GetStyle().ItemSpacing.x;
                    const float tw = std::max(ImGui::CalcTextSize(address.c_str()).x, ImGui::CalcTextSize(dots).x);
                    const float half = (w - tw - 2 * sp) * 0.5f;
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(text);
                    ImGui::SameLine(0, sp + tw - ImGui::CalcTextSize(text).x);  // the buttons stay put as it shows or hides
                    if (button(tr(shown ? "online.hide" : "online.show"), kMint, true, half)) shown = !shown;
                    bool focused = nav_focused();
                    ImGui::SameLine();
                    if (button(tr("online.copy"), kMint, true, half)) {
                        ImGui::SetClipboardText(address.c_str());
                        toast(tr("online.copied"));
                    }
                    return focused || nav_focused();
                });
            }
            const nx::AddressResult a = nx::address_check_result();
            std::string join_text;
            switch (a.check) {
            case nx::AddressCheck::Running: join_text = tr("online.join.running"); break;
            case nx::AddressCheck::Bad: join_text = tr("online.join.bad"); break;
            case nx::AddressCheck::NoAnswer: join_text = tr("online.join.no_answer"); break;
            case nx::AddressCheck::Found: join_text = trf("online.join.found", a.island); break;
            case nx::AddressCheck::Idle: break;
            }
            static char join[128] = {};
            static bool loaded = false;
            if (!loaded) {
                loaded = true;
                std::snprintf(join, sizeof join, "%s", g_game_ini.get("online.join").c_str());
                nx::address_check_start(join);
            }
            // The address field, and Test beside it once there is one.
            setting_line(tr("online.join"), tr("online.join.desc"), [&](float w, float, bool) {
                const float test_w = join[0] ? button_width(tr("online.join.test")) : 0.0f;
                ImGui::SetNextItemWidth(join[0] ? w - test_w - ImGui::GetStyle().ItemSpacing.x : w);
                nx::ui::hz_next_input("##join");
                if (ImGui::InputText("##join", join, sizeof join)) save_game_ini("online.join", join);
                nav_item();
                bool focused = ImGui::IsItemFocused();
                if (ImGui::IsItemDeactivatedAfterEdit()) nx::address_check_start(join);
                if (join[0]) {
                    ImGui::SameLine();
                    if (button(tr("online.join.test"), kMint, true, test_w)) nx::address_check_start(join);
                    focused |= nav_focused();
                }
                return focused;
            });
            if (!join_text.empty()) words(join_text.c_str());
        }
    });
}

}  // namespace launcher
