// The replay of recorded NVN command lists into a Vulkan command buffer: render targets, clears, calls into other
// lists, copies; draws and state go to nvn_draw.cpp.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "nvn/replay/nvn_draw_state.h"
#include "nvn/vk/nvn_vk.h"
#include "platform/platform.h"

namespace nx::nvn {

using namespace nx::vk;

// Called lists lie anywhere in memory and most hold a command or two: the header of the fourth call from here is
// fetched, and what the second one's, fetched before, points to.
static void prefetch_calls(const CmdList::Call* call, const CmdList::Call* end) {
    auto fetch = [](const void* p, size_t size) {
        for (size_t at = 0; at < std::min<size_t>(size, 256); at += 64) __builtin_prefetch(static_cast<const char*>(p) + at);
    };
    if (end - call > 4 && call[4].list) fetch(call[4].list, sizeof(CmdList));
    if (end - call > 2 && call[2].list) {
        const CmdList& l = *call[2].list;
        fetch(l.cmds.data(), l.cmds.size() * sizeof(Cmd));
        fetch(l.blobs.bytes.data(), l.blobs.bytes.size());
    }
}

// Live: a file trace_cmds ("<count>") in the data folder traces the next <count> ops as NX_TRACE_CMDS does (checked
// once a second at a top-level list, then deleted).
int live_trace_cmds() {
    static int n = 0;
    static uint64_t next = 0;
    if (uint64_t now = plat::monotonic_ns(); now >= next && plat::debug_files()) {
        next = now + 1'000'000'000;
        const std::string path = plat::data_root() + "/trace_cmds";
        if (FILE* f = plat::fopen_utf8(path, "rb")) {
            if (std::fscanf(f, "%d", &n) != 1) n = 0;
            std::fclose(f);
            std::remove(path.c_str());
            log("trace_cmds: the next %d ops (from draw %llu)", n, (unsigned long long)(*replay::g_stats).done);
        }
    }
    int r = n;
    n = 0;
    return r;
}

// One command as replay_list replays it, CallList apart (nvn_parallel.cpp replays a flattened frame with it).
void replay_cmd(VkCommandBuffer& cb, Targets& st, const Cmd& c, const CmdList& list) {
    if (c.op == Cmd::SetRenderTargets || c.op == Cmd::CopyTextureToTexture || c.op == Cmd::CopyBufferToTexture ||
        c.op == Cmd::CopyTextureToBuffer)
        (*replay::g_state_gen)++;
    if (c.op == Cmd::SetRenderTargets || c.op == Cmd::ClearColor || c.op == Cmd::ClearDepthStencil ||
        c.op == Cmd::CopyTextureToTexture || c.op == Cmd::CopyBufferToTexture || c.op == Cmd::CopyTextureToBuffer)
        draw_merge_flush();
    switch (c.op) {
        case Cmd::SetRenderTargets: {  // the pass ends only when a draw or clear needs other targets
            static const bool always = std::getenv("NX_TARGETS_BREAK") != nullptr;  // bisecting: the pass always ends
            if (always) draw_end_rendering(cb, 7);
            TargetsInfo t;
            if (c.blob < list.blobs.size() && list.blobs[c.blob].size() == sizeof t)
                std::memcpy(&t, list.blobs[c.blob].data(), sizeof t);
            st.color_count = c.n;
            for (uint32_t k = 0; k < 8; k++) st.colors[k] = t.colors[k];
            st.depth = t.depth;
            st.views = t.views;
            break;
        }
        case Cmd::ClearColor:
        case Cmd::ClearDepthStencil: draw_clear(cb, st, c); break;
        case Cmd::CopyTextureToTexture:
            draw_end_rendering(cb, 5);
            if (gpu_profile_on()) gpu_profile_mark(cb, "texture copies");
            replay_copy(cb, c, list);
            if (gpu_profile_on()) gpu_profile_mark(cb, "outside passes (clears, uploads, copies)");
            break;
        case Cmd::CopyBufferToTexture:
        case Cmd::CopyTextureToBuffer:
            draw_end_rendering(cb, 5);
            replay_buffer_copy(cb, c, list);
            break;
        default:
            draw_command(cb, c, list, st);
            // NX_PIPELINED: after the submit's last dispatch the rest goes into a second command buffer.
            if (c.op == Cmd::DispatchCompute) cb = frame_after_dispatch(cb);
            break;
    }
}

void replay_list(VkCommandBuffer cb, Targets& st, const CmdList& list, int depth) {
    if (skin_lists_on()) skin_list_replayed(list, depth);
    static int live_n = 0;
    if (depth == 0 && live_n <= 0) live_n = live_trace_cmds();
    resolve_calls(list, depth);  // nothing left to do after frame_plan_split
    const CmdList::Call* call = list.calls.data();
    const CmdList::Call* const calls_end = call + list.calls.size();
    // NX_TRACE_CMDS=<first draw>: the ops replayed from that draw on (20000), with n, mask and a[0].
    static const char* tc = std::getenv("NX_TRACE_CMDS");
    static const uint64_t tc_from = tc ? std::strtoull(tc, nullptr, 10) : 0;
    static int tc_n = 0;
    const bool traced = tc || live_n > 0;
    for (const Cmd& c : list.cmds) {
        cb = frame_chunk(frame_cb(cb), (*replay::g_stats).done, pass_open());  // part of the submit queued early
        if (traced && ((tc && (*replay::g_stats).done >= tc_from && tc_n++ < 20000) || live_n-- > 0))
            log("cmd after draw %llu: op %u n %u mask %x a0 %llx a1 %llx i %d %d %d %d f %g %g %g %g depth %d",
                (unsigned long long)(*replay::g_stats).done, unsigned(c.op), c.n, c.mask, (unsigned long long)c.a[0],
                (unsigned long long)c.a[1], c.i[0], c.i[1], c.i[2], c.i[3], c.f[0], c.f[1], c.f[2], c.f[3], depth);
        if (c.op == Cmd::CallList) {
            if (depth < 8) {
                prefetch_calls(call, calls_end);
                if (const CmdList* l = call++->list) {
                    replay_list(cb, st, *l, depth + 1);
                    cb = frame_cb(cb);  // NX_PIPELINED: the called list may have split the submit
                } else {
                    static uint64_t missing = 0;
                    if (++missing <= 20 || missing % 1000 == 0)
                        log("nvn: called handle %llx is unknown (%llu calls of unknown handles): %s",
                            (unsigned long long)c.a[0], (unsigned long long)missing,
                            explain_handle(c.a[0]).c_str());
                }
            }
            continue;
        }
        replay_cmd(cb, st, c, list);
    }
}

}  // namespace nx::nvn
