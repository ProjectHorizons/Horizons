// Per-submit upload reuse. A draw's buffers are copied from guest memory into the upload ring when it is replayed;
// without this the same camera block, scene constants and vertex buffers are copied again for every draw that binds
// them. Within one submit guest memory only changes through inline uniform updates (UpdateUniformBuffer, which
// invalidates what it overlaps) and compute results (ranges a dispatch writes are read from their written copy,
// nvn_written.cpp, and invalidated here): a copy made once can serve every later draw of the submit that binds the
// same bytes.
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "nvn/texture/nvn_copy_table.h"
#include "nvn/replay/nvn_draw_state.h"

namespace nx::nvn::replay {

namespace {

struct Entry {
    uint64_t size = 0, padded = 0;
    Upload upload;
};
// Several sizes of one address are rare, so the latest one is kept. Per replaying thread (docs/PARALLEL_REPLAY.md): a
// worker shares copies within its own segments.
PerThread<CopyTable<Entry>> g_table;
PerThread<uint64_t> g_saved, g_copied, g_data, g_copies_n, g_big_pads;  // g_data: bytes of guest data among g_copied

}  // namespace

PerThread<uint64_t> g_upload_epoch{1};

Upload dedup_upload(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    write_back_before_read(p, size, "dedup");
    if (!p || !size) {
        Upload u = upload_alloc(padded, align);
        std::memset(u.ptr, 0, padded);
        return u;
    }
    static const bool off = std::getenv("NX_NO_DEDUP") != nullptr;  // bisecting: a fresh copy every time
    const Entry* e = off ? nullptr : (*g_table).find(p);
    if (e && e->size == size && e->padded == padded && e->upload.offset % align == 0) {
        (*g_saved) += padded;
        return e->upload;
    }
    Upload u = upload_alloc(padded, align);
    std::memcpy(u.ptr, p, size);
    if (padded > size) std::memset(u.ptr + size, 0, padded - size);
    (*g_table).put(p, size, {size, padded, u});
    (*g_copied) += padded, (*g_data) += size, (*g_copies_n)++, (*g_big_pads) += padded >= 0x10000;
    return u;
}

void dedup_reset() {
    (*g_table).clear();
    (*g_upload_epoch)++;
}

void dedup_invalidate(const uint8_t* p, uint64_t size) {
    (*g_upload_epoch)++;
    (*g_table).invalidate(p, size);
}

// c[0] (DriverConstants): the descriptors of what is bound, which compute shaders search to find the buffer an address
// falls in (they write garbage with a zero table), a dispatch's group counts, and the maximum point size.
std::array<uint8_t, 0x1000> driver_constants(ShaderStage stage, int st) {
    DriverConstants c0{};
    auto put = [](DriverConstants::Descriptor& d, const Range& r) {
        d = {.address = r.address, .size = uint32_t(std::min<uint64_t>(r.size, 0xFFFFFFFFu))};
    };
    if (stage == ShaderStage::Compute) {
        std::memcpy(c0.compute.groups, (*g_state).dispatch_groups, sizeof c0.compute.groups);
        for (int n = 0; n < 16; n++) put(c0.compute_uniforms[n], (*g_state).uniforms[st][n]);
        for (int n = 0; n < 16; n++) put(c0.compute_storage[n], (*g_state).storage[st][n]);
    } else {
        auto& storage = stage == ShaderStage::Fragment ? c0.fragment_storage : c0.vertex_storage;
        for (int n = 0; n < 16; n++) put(storage[n], (*g_state).storage[st][n]);
        c0.max_point_size = 2047.9375f;
    }
    std::array<uint8_t, 0x1000> out;
    std::memcpy(out.data(), &c0, sizeof c0);
    return out;
}

void dedup_log() {
    if ((*g_copied) + (*g_saved))
        log("nvn: uploads copied %.1f MB (%.1f MB of data, %llu copies, %llu padded to 64 KB), reused %.1f MB",
            double((*g_copied)) / 1e6, double((*g_data)) / 1e6, (unsigned long long)(*g_copies_n), (unsigned long long)(*g_big_pads),
            double((*g_saved)) / 1e6);
    (*g_copied) = (*g_saved) = (*g_data) = (*g_copies_n) = (*g_big_pads) = 0;
}

}  // namespace nx::nvn::replay
