// Clears (split from nvn_draw.cpp). A clear of targets other than the open pass's is kept pending and becomes the
// loadOp CLEAR of the pass the next draw begins on the same targets (same extent, so the same area as a
// vkCmdClearAttachments quad): a pass that loads every attachment only for the clear to overwrite it is a
// full-resolution load on a tile GPU. Passes that do not touch the cleared images may come in between. Anything else
// first (a cleared image drawn into with other targets or sampled, a dispatch, a copy, the submit's end) clears it in
// a pass of its own with no draw.
// NX_EAGER_CLEARS=1: clear in the pass right away (bisecting).
// Clears are channel-masked, as on Maxwell: a clear with some channels masked off is never a loadOp; it runs in the
// pass as a fullscreen draw with that write mask (nvn_mask_clear.cpp). NX_CLEARS_SCISSOR=1: also clipped to the
// scissor (vkCmdClearAttachments on its rectangle; off by default, see draw_clear). NX_CLEARS_NO_MASK=1: all-channel
// clears (bisecting).
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

#include "nvn_draw_state.h"
#include "nvn_ultrawide.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

struct Pending {
    bool on = false;
    Targets t;
    uint32_t colors = 0;  // bit c: colour target c cleared
    VkClearValue color[8]{};
    VkImageAspectFlags ds = 0;
    VkClearValue depth{};
};
// Clears of several sets of targets wait side by side: ACNH clears the scene, then draws the shadow map, then the
// scene. No two of them clear the same image. Per replaying thread (docs/PARALLEL_REPLAY.md).
PerThread<std::array<Pending, 4>> g_pending;
PerThread<bool> g_flushing;  // a pass with no draw is open for its clears only
PerThread<uint64_t> g_deferred, g_as_load, g_alone, g_transfer;
PerThread<uint64_t> g_scissored, g_masked, g_mask_fallback, g_scissor_lost;

// begin_rendering's render area for these targets: the smallest attachment at its level.
VkExtent2D targets_extent(const Targets& t) {
    VkExtent2D e{UINT32_MAX, UINT32_MAX};
    auto fold = [&](uint64_t guest, uint32_t level) {
        GpuImage* img = guest ? image_of(guest) : nullptr;
        if (!img) return;
        level = std::min<uint32_t>(level, img->levels - 1);
        e = {std::min(e.width, std::max(1u, img->width >> level)), std::min(e.height, std::max(1u, img->height >> level))};
    };
    for (uint32_t k = 0; k < t.color_count; k++) fold(t.colors[k], t.views.level[k]);
    if (GpuImage* d = t.depth ? image_of(t.depth) : nullptr; d && d->aspect != VK_IMAGE_ASPECT_COLOR_BIT)
        fold(t.depth, t.views.level[8]);
    return e;
}

bool clears_image(const Pending& p, const GpuImage* img) {
    if (!p.on || !img) return false;
    for (uint32_t k = 0; k < p.t.color_count; k++)
        if ((p.colors >> k & 1) && p.t.colors[k] && image_of(p.t.colors[k]) == img) return true;
    return p.ds && p.t.depth && image_of(p.t.depth) == img;
}

}  // namespace

bool clears_pending_image(const GpuImage* img) {
    for (const Pending& p : *g_pending)
        if (clears_image(p, img)) return true;
    return false;
}

namespace {

// Where each cleared attachment of `pend` is in `t` (slot, or -1): the same texture and view at the same render area.
bool pending_slots(const Pending& pend, const Targets& t, int slot[9]) {
    const Targets& p = pend.t;
    for (uint32_t k = 0; k < 9; k++) slot[k] = -1;
    for (uint32_t k = 0; k < p.color_count; k++) {
        if (!(pend.colors >> k & 1)) continue;
        for (uint32_t j = 0; j < t.color_count && slot[k] < 0; j++)
            if (t.colors[j] == p.colors[k] && t.views.level[j] == p.views.level[k] &&
                t.views.layer[j] == p.views.layer[k] && t.views.format[j] == p.views.format[k])
                slot[k] = int(j);
        if (slot[k] < 0) return false;
    }
    if (pend.ds) {
        if (t.depth != p.depth || t.views.level[8] != p.views.level[8] || t.views.layer[8] != p.views.layer[8])
            return false;
        slot[8] = 8;
    }
    if (targets_same(t, p)) return true;
    // NX_CLEARS_SUBSET=1: also a pass on more targets with the same area. Off: no faster, and it showed glitches.
    static const bool subset = std::getenv("NX_CLEARS_SUBSET") != nullptr;
    if (!subset) return false;
    VkExtent2D a = targets_extent(t), b = targets_extent(p);
    return a.width == b.width && a.height == b.height;
}

}  // namespace

uint32_t clears_apply(const Targets& t, VkRenderingAttachmentInfo* colors, VkRenderingAttachmentInfo& depth,
                      VkRenderingAttachmentInfo& stencil) {
    uint32_t cleared = 0;
    for (Pending& p : *g_pending) {
        int slot[9];
        if (!p.on || !pending_slots(p, t, slot)) continue;
        for (uint32_t k = 0; k < 8; k++)
            if (slot[k] >= 0 && colors[slot[k]].imageView) {
                colors[slot[k]].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                colors[slot[k]].clearValue = p.color[k];
                cleared |= 1u << slot[k];
            }
        if (p.ds && depth.imageView) {
            depth.clearValue = stencil.clearValue = p.depth;
            if (p.ds & VK_IMAGE_ASPECT_DEPTH_BIT) depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            if (p.ds & VK_IMAGE_ASPECT_STENCIL_BIT) stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            cleared |= 1u << 8;
        }
        p.colors = 0, p.on = p.ds && !depth.imageView;  // a pass may begin without the depth (begin_rendering)
        (*g_as_load)++;
    }
    return cleared;
}

// A pending clear that no pass takes, as transfer clears instead of an empty pass: on Adreno each pass makes the
// driver's per-pass objects. A pending clear covers its whole target (draw_clear defers only those), so clearing the
// view's level and layer is the same. Not for a view in another format than its image (a loadOp clears through the
// view, an sRGB view encodes), nor for 3D images (a transfer clear takes every slice): those keep the pass. Android by
// default (MoltenVK encodes a transfer clear as a Metal encoder of its own); NX_CLEARS_PASS=1: the pass;
// NX_CLEARS_TRANSFER=1: elsewhere too.
bool transfer_clears() {
    static const bool on = [] {
#if defined(__ANDROID__)
        return std::getenv("NX_CLEARS_PASS") == nullptr;
#else
        return std::getenv("NX_CLEARS_TRANSFER") != nullptr;
#endif
    }();
    return on;
}

bool clears_transfer(VkCommandBuffer cb, Pending& p) {
    const Targets& t = p.t;
    GpuImage* imgs[9] = {};
    for (uint32_t k = 0; k < t.color_count; k++) {
        if (!(p.colors >> k & 1)) continue;
        GpuImage* img = t.colors[k] ? image_of(t.colors[k]) : nullptr;
        if (!img) continue;
        if (img->view_type == VK_IMAGE_VIEW_TYPE_3D || view_format(*img, t.views.format[k]) != img->format) return false;
        imgs[k] = img;
    }
    if (p.ds) {
        GpuImage* d = t.depth ? image_of(t.depth) : nullptr;
        if (d && (d->aspect & p.ds) != p.ds) return false;
        imgs[8] = d;
    }
    for (uint32_t k = 0; k < 9; k++) {
        GpuImage* img = imgs[k];
        if (!img) continue;
        if ((img->layout != VK_IMAGE_LAYOUT_GENERAL || !img->rendered) && worker_bail("clear target")) return true;
        transition(cb, *img, VK_IMAGE_LAYOUT_GENERAL);  // as begin_rendering: rendered images stay GENERAL
        if (!img->rendered) img->rendered = true;
        uint32_t level = std::min<uint32_t>(t.views.level[k], img->levels - 1);
        uint32_t layer = std::min<uint32_t>(t.views.layer[k], img->layers - 1);
        if (k < 8) {
            VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, level, 1, layer, 1};
            p_vkCmdClearColorImage(cb, img->image, VK_IMAGE_LAYOUT_GENERAL, &p.color[k].color, 1, &r);
        } else {
            VkImageSubresourceRange r{p.ds, level, 1, layer, 1};
            p_vkCmdClearDepthStencilImage(cb, img->image, VK_IMAGE_LAYOUT_GENERAL, &p.depth.depthStencil, 1, &r);
        }
    }
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr,
                           0, nullptr);
    p.on = false;
    (*g_transfer)++;
    return true;
}

// The clears of `p` in a pass with no draw. Without the attachments it leaves alone: they would be loaded and stored
// as they are.
void flush_one(VkCommandBuffer cb, Pending& p) {
    (*g_alone)++;
    if (transfer_clears() && clears_transfer(cb, p)) return;
    auto rendered = [](uint64_t guest) {
        const GpuImage* img = guest ? image_of(guest) : nullptr;
        return !img || img->rendered;  // a new one is cleared to 0 by its first pass
    };
    if (!p.ds && rendered(p.t.depth)) p.t.depth = 0;
    if (!p.colors && std::all_of(p.t.colors, p.t.colors + p.t.color_count, rendered)) p.t.color_count = 0;
    const Targets t = p.t;
    (*g_as_load)--;        // counted by clears_apply
    *g_flushing = true;
    pass_begin(cb, t);     // takes the clears as its loadOps
    *g_flushing = false;
    p.on = false;
    pass_end_only(cb, 3);
}

void clears_flush(VkCommandBuffer cb) {
    for (Pending& p : *g_pending)
        if (p.on) flush_one(cb, p);
}

void clears_flush_for(VkCommandBuffer cb, const Targets& t) {
    if (*g_flushing) return;  // it draws nothing: a clear still waiting comes after it as well
    for (Pending& p : *g_pending) {
        int slot[9];
        if (!p.on || pending_slots(p, t, slot)) continue;
        bool shared = clears_image(p, t.depth ? image_of(t.depth) : nullptr);
        for (uint32_t k = 0; k < t.color_count; k++) shared |= clears_image(p, t.colors[k] ? image_of(t.colors[k]) : nullptr);
        if (shared) flush_one(cb, p);
    }
}

void clears_begin_submit() { *g_pending = {}; }

void clears_log() {
    log("nvn clears: %llu deferred to the next pass on their targets, %llu of those passes with draws, %llu alone "
        "(%llu of those as transfer clears)", (unsigned long long)(*g_deferred), (unsigned long long)(*g_as_load),
        (unsigned long long)(*g_alone), (unsigned long long)(*g_transfer));
    log("nvn clears: %llu scissored (%llu of those outside the pass: whole target), %llu channel-masked (%llu of those "
        "all channels: integer target or no pipeline)", (unsigned long long)(*g_scissored),
        (unsigned long long)(*g_scissor_lost), (unsigned long long)(*g_masked), (unsigned long long)(*g_mask_fallback));
}

// Clears run inside the render pass of the current targets (vkCmdClearAttachments), or become the loadOps of the
// next one (above): on MoltenVK a transfer clear between passes is a Metal encoder of its own and makes the next pass
// reload its targets. Depth and stencil clears honour the call's masks.
PerThread<PlannedRender> t_planned_render;

// A conditional SetRenderEnable (nvn_binds.cpp) read where the replay is. A parallel replay worker takes the decision
// the plan made in order (walk_state): the reports after it may be written already.
bool render_condition(const Cmd& c) {
    if (PlannedRender& p = *t_planned_render; p.on) return p.next < p.on->size() ? (*p.on)[p.next++] : true;
    const uint8_t* p = replay::guest_bytes(c.a[0]);
    if (!p) return true;
    uint64_t v[3];
    std::memcpy(v, p, sizeof v);
    return (v[0] == v[2]) == (c.n == 0);
}

void draw_clear(VkCommandBuffer cb, const Targets& t, const Cmd& c) {
    if ((*t_bail)) return;
    bool color = c.op == Cmd::ClearColor;
    uint64_t guest = color ? (c.n < 8 ? t.colors[c.n] : 0) : t.depth;
    GpuImage* img = guest ? image_of(guest) : nullptr;
    if (!img || color != (img->aspect == VK_IMAGE_ASPECT_COLOR_BIT)) return;
    if (color && !(c.mask & 0xF)) return;  // no channel enabled
    if (!(*replay::g_state).render_enable) return;  // SetRenderEnable gates clears as it does draws
    VkClearAttachment a{};
    if (color) {
        a.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, a.colorAttachment = c.n;
        std::memcpy(a.clearValue.color.float32, c.f, 16);
    } else {
        if ((c.mask & 1) && (img->aspect & VK_IMAGE_ASPECT_DEPTH_BIT)) a.aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
        if ((c.mask >> 8 & 0xFF) && (img->aspect & VK_IMAGE_ASPECT_STENCIL_BIT)) a.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
        if (!a.aspectMask) return;
        a.clearValue.depthStencil = {c.f[0], c.n};
    }
    uint32_t level = color ? t.views.level[c.n] : t.views.level[8];
    VkExtent2D full{std::max(1u, img->width >> level), std::max(1u, img->height >> level)};
    static const bool transfer = std::getenv("NX_TRANSFER_CLEARS") != nullptr;  // bisecting: whole-image clears
    static const bool eager = std::getenv("NX_EAGER_CLEARS") != nullptr;
    // Off unless NX_CLEARS_SCISSOR=1: clipping clears to the bound scissor left whole regions uncleared, so NVN's
    // clears are not scissored the way this reads it.
    static const bool no_scissor = std::getenv("NX_CLEARS_SCISSOR") == nullptr;
    static const bool no_mask = std::getenv("NX_CLEARS_NO_MASK") != nullptr;
    // The part of the target the clear covers: the scissor (pass coordinates, as the draws') within the target.
    VkRect2D rect{{0, 0}, full};
    if (!no_scissor && (*replay::g_state).has_scissor) {
        int32_t s[4] = {(*replay::g_state).scissor[0], (*replay::g_state).scissor[1], (*replay::g_state).scissor[2],
                        (*replay::g_state).scissor[3]};
        if (img->uw) {  // a resized screen target (nvn_ultrawide.cpp): the guest's span, scaled
            uw_span(s[0], s[2], full.width, img->sx);
            uw_span(s[1], s[3], full.height, img->sy);
        }
        int64_t x0 = std::max(0, s[0]), y0 = std::max(0, s[1]);
        int64_t x1 = std::min<int64_t>(int64_t(s[0]) + std::max(0, s[2]), full.width);
        int64_t y1 = std::min<int64_t>(int64_t(s[1]) + std::max(0, s[3]), full.height);
        if (x1 <= x0 || y1 <= y0) return;  // nothing of the target inside the scissor
        rect = {{int32_t(x0), int32_t(y0)}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
    }
    bool scissored =
        rect.offset.x || rect.offset.y || rect.extent.width < full.width || rect.extent.height < full.height;
    bool masked = color && !no_mask && (c.mask & 0xF) != 0xF;
    (*g_scissored) += scissored, (*g_masked) += masked;
    if (!transfer && !eager && !scissored && !masked && !pass_open_on(t)) {
        VkExtent2D e = targets_extent(t);
        if (full.width <= e.width && full.height <= e.height) {  // the pass covers it: a loadOp can clear it
            pass_end_only(cb, 3);  // other targets' pass
            Pending* p = nullptr;
            for (Pending& q : *g_pending) {
                if (!q.on) continue;
                if (targets_same(q.t, t)) p = &q;  // its slots index its own targets
                else if (clears_image(q, img)) flush_one(cb, q);
            }
            if (!p || !p->on) {  // a flushed one's pass may have taken it
                auto free = std::find_if((*g_pending).begin(), (*g_pending).end(), [](const Pending& q) { return !q.on; });
                if (free == (*g_pending).end()) clears_flush(cb), free = (*g_pending).begin();
                p = &(*free = {true, t});
            }
            if (color) {
                p->colors |= 1u << c.n;
                p->color[c.n] = a.clearValue;
            } else {
                if (a.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) p->depth.depthStencil.depth = c.f[0];
                if (a.aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT) p->depth.depthStencil.stencil = c.n;
                p->ds |= a.aspectMask;
            }
            (*g_deferred)++;
            replay::trace_pass("clear deferred: slot, mask", t, color ? c.n : 8, c.mask);
            return;
        }
    }
    if (!pass_open_on(t)) {
        draw_end_rendering(cb, 3);
        pass_begin(cb, t);
    }
    VkExtent2D pe = pass_extent();
    if (transfer && !color) a.aspectMask = img->aspect;  // whole-image clears ignore the masks
    bool in_pass = rect.offset.x + rect.extent.width <= pe.width && rect.offset.y + rect.extent.height <= pe.height;
    if (transfer || !in_pass) {
        // The pass is smaller than this target (a larger shared depth buffer): clear all of it, outside the pass.
        (*g_scissor_lost) += scissored, (*g_mask_fallback) += masked;
        draw_end_rendering(cb, 4);
        if (img->layout != VK_IMAGE_LAYOUT_GENERAL && worker_bail("clear layout")) return;
        transition(cb, *img, VK_IMAGE_LAYOUT_GENERAL);
        VkImageSubresourceRange r{a.aspectMask, std::min<uint32_t>(level, img->levels - 1), 1,
                                  std::min<uint32_t>(color ? t.views.layer[c.n] : t.views.layer[8], img->layers - 1), 1};
        if (color)
            p_vkCmdClearColorImage(cb, img->image, VK_IMAGE_LAYOUT_GENERAL, &a.clearValue.color, 1, &r);
        else
            p_vkCmdClearDepthStencilImage(cb, img->image, VK_IMAGE_LAYOUT_GENERAL, &a.clearValue.depthStencil, 1, &r);
        return;
    }
    if (masked && mask_clear(cb, t, c.n, c.mask & 0xF, c.f, rect)) {
        pass_mark_written(1u << c.n);
        return;
    }
    (*g_mask_fallback) += masked;
    VkClearRect r{rect, 0, 1};  // unscissored: all of the target, which is the pass's area
    replay::trace_pass("clear in pass: slot, mask | bound channel mask << 8", t, color ? c.n : 8,
                       c.mask | (color ? uint32_t((*replay::g_state).mask.mask[c.n]) << 8 : 0));
    p_vkCmdClearAttachments(cb, 1, &a, 1, &r);
    pass_mark_written(color ? 1u << c.n : 1u << 8);  // a later draw sampling it needs a fresh pass
}

}  // namespace nx::nvn
