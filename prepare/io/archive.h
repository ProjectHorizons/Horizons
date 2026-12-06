// The game in one file: an NX archive (.nx, github.com/fab918/nxformat, docs/SPEC.md 0.3) or an NUP container (.nup,
// github.com/a55uka/nup, SPEC.md 1.0-draft). Both hold the ExeFS and RomFS of a dump already decrypted, as plain
// files: no keys, nothing here decrypts. An NX whose snapshots hold NCAs (its "native" units) is refused like an NSP.
//
// What is taken of one file: Animal Crossing: New Horizons' ExeFS and RomFS with its newest update applied, and the
// RomFS of each of its add-ons (01006F8002327xxx).
//   NX   every snapshot is a complete tree (SPEC §8): the update of the highest numeric_content_version, else the
//        base; its root holds exefs/ and romfs/ (the packer's names, packer/src/import/tree.rs). An add-on snapshot
//        (type 2) names its title in content_id (ADDON_TITLE_ID: u64 little-endian, then 8 zero bytes).
//   NUP  an update holds what its updates/<version>/ folder held (tools/nup/nup/pack.py): the RomFS is the base's
//        shadowed by each update's paths in version order (SPEC Appendix A); the ExeFS the newest that has one.
// Each file's SHA-256 (NX content_sha256, NUP sha256) is checked as it is read.
//
// Or the game as Nintendo packs it (package.cpp): NSP and XCI files, encrypted, read with the player's own prod.keys
// and title.keys. The files picked together are one archive: the base game, an update (its RomFS a patch of the
// base's, BKTR) and add-ons, in any number of files.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nx::prepare {

// .nx or .nup (any case).
bool is_archive(const std::string& name);

struct ArchiveFile {
    std::string path;  // below its tree's exefs/ or romfs/, '/' between the parts
    uint64_t size = 0;
    uint64_t ref = 0;  // the format's file record
    uint8_t sha256[32] = {};
    bool has_sha256 = true;  // NSP and XCI files record none per file
};

struct ArchiveAddon {
    uint64_t title_id = 0;
    std::vector<ArchiveFile> romfs;
    std::string from;  // the NSP or XCI file it is in ("" the one archive)
};

class Archive {
public:
    // false, with `error` in English, when the file is no archive of either format or is damaged.
    static std::unique_ptr<Archive> open(const std::string& path, std::string& error);
    virtual ~Archive() = default;

    const char* format = "";  // "NX", "NUP", "NSP", "XCI", "NSP, XCI"
    bool has_game = false;    // ACNH's base or an update of it
    bool has_base = false;
    uint32_t base_version = 0, update_version = 0;  // the title versions; update_version 0: none
    size_t updates = 0;
    std::vector<ArchiveFile> exefs, romfs;
    std::vector<ArchiveAddon> addons;
    std::vector<uint64_t> other_titles;  // what else it holds, left alone
    std::string unreadable;              // why ACNH's trees cannot be taken ("" fine): an NX of NCAs
    // NSP and XCI: what each file picked was found to hold, in English ("base game", "update 3.0.3", ...).
    std::vector<std::pair<std::string, std::string>> parts;

    // The first `n` bytes of `f` (all of it when shorter), not checked against its SHA-256.
    bool read_head(const ArchiveFile& f, size_t n, std::vector<uint8_t>& out, std::string& error);
    // `f` written to `to` (UTF-8 path, its folder made), its SHA-256 checked; a file left behind on failure is
    // removed. `progress` gets the bytes written by this call so far.
    bool extract(const ArchiveFile& f, const std::string& to, std::string& error,
                 const std::atomic<bool>* cancel = nullptr, const std::function<void(uint64_t)>& progress = {});

protected:
    // `f`'s bytes in order to `sink`, which returns false to stop (not an error).
    using Sink = std::function<bool(const uint8_t*, size_t)>;
    virtual bool stream(const ArchiveFile& f, const Sink& sink, std::string& error) = 0;
};

// .nsp or .xci (any case).
bool is_package(const std::string& name);

// A name that stays inside the folder it is unpacked into on every system: no separator ('\\' too, for Windows), no
// drive or stream (':'), no NUL, not '.' or '..'.
bool plain_name(const std::string& n);

// NSP and XCI files, decrypted with the keys in `prod_keys` (header_key, key_area_key_application_XX, titlekek_XX) and
// `title_keys` (rights id = title key), which may be "": a common ticket in the files picked serves too, and an NCA
// with no rights id uses its key area. nullptr, with `error` in English, when a file is no NSP or XCI, is damaged, or
// a key is missing or wrong; `keyless` then gets the files whose title key is nowhere.
std::unique_ptr<Archive> open_packages(const std::vector<std::string>& paths, const std::string& prod_keys,
                                       const std::string& title_keys, std::string& error,
                                       std::vector<std::string>* keyless = nullptr);

// What the player picked as one archive: an NX or NUP file, or NSP and XCI files with their keys.
std::unique_ptr<Archive> open_archive(const std::vector<std::string>& paths, const std::string& prod_keys,
                                      const std::string& title_keys, std::string& error,
                                      std::vector<std::string>* keyless = nullptr);

}  // namespace nx::prepare
