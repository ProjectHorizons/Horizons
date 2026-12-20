// The SDK's AES-128 block loops, with the host's AES instructions over whole blocks. The recompiled loops run them one
// guest instruction at a time through memory; the save (10 MB, decrypted at boot, encrypted as it is written) and
// the signed game data spend most of their time there.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <nx/guest.h>
#include <nx/runtime.h>

#include "mods/mods.h"
#include "util/aes_blocks.h"

namespace nx {

#ifdef NX_AES_BLOCKS
namespace {

// nn::crypto::detail::CtrModeImpl<AesEncryptor<16>>
struct Ctr {
    const void* round_keys;
    uint8_t counter[16];
};
static_assert(offsetof(Ctr, counter) == 8);

// nn::crypto::detail::CbcMacImpl. The last block is held back: a CMAC treats the message's last one differently.
struct CbcMac {
    uint8_t mac[16];
    uint8_t block[16];
    uint64_t held;  // bytes in block
    const void* round_keys;
};
static_assert(offsetof(CbcMac, held) == 0x20 && offsetof(CbcMac, round_keys) == 0x28);

// CtrModeImpl::ProcessBlocks(uint8_t* dst, const uint8_t* src, int blocks)
void ctr_blocks(CPU& c, uint64_t, Fn, int) {
    auto* ctr = as<Ctr>(c.x[0]);
    if (const int32_t n = int32_t(c.x[3]); n > 0)
        aes::ctr(ctr->round_keys, ctr->counter, as<uint8_t>(c.x[1]), as<uint8_t>(c.x[2]), size_t(n));
}

// CbcMacImpl::Update<AesEncryptor<16>>(const void* data, size_t size)
void cbc_mac_update(CPU& c, uint64_t address, Fn fn, int) {
    auto* m = as<CbcMac>(c.x[0]);
    const size_t blocks = c.x[2] / 16;
    if (blocks && (m->held == 0 || m->held == sizeof m->block)) {
        const auto* data = as<uint8_t>(c.x[1]);
        if (m->held) aes::cbc_mac(m->round_keys, m->mac, m->block, 1);
        aes::cbc_mac(m->round_keys, m->mac, data, blocks - 1);
        std::memcpy(m->block, data + 16 * (blocks - 1), 16);
        m->held = sizeof m->block;
        c.x[1] += 16 * blocks, c.x[2] -= 16 * blocks;
        if (!c.x[2]) return;
    }
    call_past_detour(c, address, fn);
}

}  // namespace
#endif

void sdk_crypto_install() {
#ifdef NX_AES_BLOCKS
    if (!__builtin_cpu_supports("aes")) return;
    const uint64_t ctr = find_symbol("_ZN2nn6crypto6detail11CtrModeImplINS0_12AesEncryptorILm16EEEE13ProcessBlocksEPhPKhi");
    const uint64_t mac = find_symbol("_ZN2nn6crypto6detail10CbcMacImpl6UpdateINS0_12AesEncryptorILm16EEEEEvPKvm");
    if (!ctr || !mac || !set_detour(ctr, ctr_blocks, 0) || !set_detour(mac, cbc_mac_update, 0))
        log("crypto: the SDK's AES loops were not found: recompiled ones only");
#endif
}

}  // namespace nx
