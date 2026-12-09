// The shader cache builder: the player started by the launcher with NX_BUILD_PIPELINES=1 (launcher/pipeline.cpp)
// compiles every pipeline it can know of into the pipeline cache before the game runs, on every core, and ends.
//
// What it builds, and from what:
//   - every program of the game's shader containers (<data root>/spirv/programs.tsv, written by the shader tool when
//     the game folder is prepared): its stage libraries, as the game queues them when it binds the program
//     (queue_stages). A draw then only links them. Render state is not needed: the libraries depend on module,
//     specialization and layout alone (stage_task).
//   - the programs that pair blocks embedded in main, which no container lists: the game pairs them in its code. Every
//     vertex block of main or of a layout archive with every fragment block of main (results.tsv's group column); of
//     159 programs a session drew, the 5 no container lists were all of this kind.
//   - every pipeline an earlier session built (<cache>.keys): whole, and its stages as a draw links them.
// Compute programs are not built: their shared memory size is in the control section, which the game folder lacks.
//
// <cache>.built holds what the last complete build was made for (driver, inputs, config.ini): the same, and the
// builder ends at once. <data root>/pipelines_build.txt is the progress the launcher shows: "<phase> <done> <total>",
// phase 0 preparing, 1 compiling, 2 finished.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "nvn_pipeline.h"
#include "nvn_vk.h"
#include "platform.h"
#include "save_storage.h"

namespace nx {

namespace {

using namespace nx::nvn;
using namespace nx::vk;

std::string read_text(const std::string& path) {
    std::string out;
    if (FILE* f = plat::fopen_utf8(path, "rb")) {
        char buf[1 << 16];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

std::vector<std::vector<std::string>> read_tsv(const std::string& path) {  // rows after the header
    std::vector<std::vector<std::string>> rows;
    std::istringstream in(read_text(path));
    std::string line;
    for (bool header = true; std::getline(in, line); header = false) {
        if (header || line.empty()) continue;
        if (line.back() == '\r') line.pop_back();
        std::vector<std::string>& r = rows.emplace_back();
        for (size_t at = 0;;) {
            size_t tab = line.find('\t', at);
            r.push_back(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
            if (tab == std::string::npos) break;
            at = tab + 1;
        }
    }
    return rows;
}

void write_progress(const std::string& path, int phase, size_t done, size_t total) {
    if (FILE* f = plat::fopen_utf8(path, "wb")) {
        std::fprintf(f, "%d %zu %zu\n", phase, done, total);
        std::fclose(f);
    }
}

}  // namespace

int pipeline_builder_main() {
    const std::string root = plat::data_root(), progress_path = root + "/pipelines_build.txt";
    write_progress(progress_path, 0, 0, 0);
    if (!vk_open() || !pipeline_cache()) {
        log("pipeline builder: no Vulkan device or no pipeline cache");
        return 1;
    }
    const std::string programs_path = root + "/spirv/programs.tsv";
    const std::string programs_text = read_text(programs_path);
    if (programs_text.empty()) {
        // A game folder prepared before the shader tool wrote it: the next preparation does.
        log("pipeline builder: no %s: prepare the game folder again to build every program", programs_path.c_str());
    }

    // What the last complete build was made for: the driver's cache identity, the inputs and the settings the
    // modules depend on (HDR, temporal AA, the depth clip patch: all in config.ini).
    VkPhysicalDeviceProperties p{};
    p_vkGetPhysicalDeviceProperties(vk_physical(), &p);
    std::string stamp = "driver " + std::to_string(p.vendorID) + " " + std::to_string(p.deviceID) + " " +
                        std::to_string(p.driverVersion) + " ";
    for (uint8_t b : p.pipelineCacheUUID) stamp += "0123456789abcdef"[b >> 4], stamp += "0123456789abcdef"[b & 15];
    auto digest = [](const std::string& s) {
        return std::to_string(hash_bytes(reinterpret_cast<const unsigned char*>(s.data()), s.size()));
    };
    const std::string compute_path = root + "/spirv/compute.tsv";
    stamp += "\nprograms " + digest(programs_text) + "\ncompute " + digest(read_text(compute_path)) + "\nkeys " +
             digest(read_text(pipeline_cache_sibling(".keys"))) + "\nconfig " + digest(read_text(root + "/config.ini")) +
             "\n";
    const std::string stamp_path = pipeline_cache_sibling(".built");
    if (read_text(stamp_path) == stamp) {
        log("pipeline builder: the pipeline cache is complete for this driver and these settings");
        write_progress(progress_path, 2, 1, 1);
        return 0;
    }

    size_t missing = 0;
    auto stage = [&](const std::string& hash) {
        const ShaderInfo* s = hash.empty() ? nullptr : shader_from_spirv(hash);
        missing += !hash.empty() && !s;
        return s;
    };
    std::set<std::pair<const ShaderInfo*, const ShaderInfo*>> pairs;
    for (const auto& r : read_tsv(programs_path))
        if (const ShaderInfo* vs = stage(r[0]); vs && vs->stage == ShaderStage::Vertex)
            if (const ShaderInfo* fs = r.size() > 1 ? stage(r[1]) : nullptr; !fs || fs->stage == ShaderStage::Fragment)
                pairs.insert({vs, fs});
    const size_t listed = pairs.size();
    std::vector<const ShaderInfo*> main_vs, main_fs;
    for (const auto& r : read_tsv(root + "/spirv/results.tsv")) {
        if (r.size() < 3 || (r[1] != "exefs" && r[1].rfind("layout_", 0) != 0)) continue;
        const ShaderInfo* s = r[2] == "vertex" || (r[2] == "fragment" && r[1] == "exefs") ? stage(r[0]) : nullptr;
        if (s) (s->stage == ShaderStage::Vertex ? main_vs : main_fs).push_back(s);
    }
    for (const ShaderInfo* vs : main_vs)
        for (const ShaderInfo* fs : main_fs) pairs.insert({vs, fs});
    std::vector<std::vector<const ShaderInfo*>> programs;
    for (const auto& [vs, fs] : pairs) programs.push_back(fs ? std::vector{vs, fs} : std::vector{vs});

    // compute.tsv (the shader tool, from the control sections): hash, work-group size, shared memory bytes.
    std::vector<const ShaderInfo*> computes;
    for (const auto& r : read_tsv(compute_path)) {
        if (r.size() < 5) continue;
        ShaderControl c;
        c.valid = true;
        for (int i = 0; i < 3; i++) c.local_size[i] = uint32_t(std::strtoul(r[1 + i].c_str(), nullptr, 10));
        c.shared_size = uint32_t(std::strtoul(r[4].c_str(), nullptr, 10));
        const ShaderInfo* s = shader_from_spirv(r[0], &c);
        missing += !s;
        if (s && s->stage == ShaderStage::Compute) computes.push_back(s);
    }

    std::vector<WarmRec> recs;
    warm_load(recs);
    std::vector<PipelineKey> keys;
    for (const WarmRec& r : recs) {
        PipelineKey k = r.key;
        k.vs = stage(r.vs), k.fs = r.fs[0] ? stage(r.fs) : nullptr;
        if (k.vs && (k.fs || !r.fs[0])) keys.push_back(k);
    }
    const bool motion = temporal_object_motion_on() && temporal_on();  // as temporal_allow sets it for each submit
    log("pipeline builder: %zu programs listed, %zu pairing main's blocks, %zu compute shaders, %zu recorded pipelines; "
        "%zu stages without SPIR-V; %u threads, %s, object motion %s",
        listed, programs.size() - listed, computes.size(), keys.size(), missing, std::max(1u, std::thread::hardware_concurrency()),
        vk_pipeline_libraries() ? "stage libraries" : "no stage libraries (whole pipelines only)",
        motion ? "on" : "off");

    const uint64_t t0 = plat::monotonic_ns();
    uint64_t shown = 0, saved = t0;
    build_offline(programs, computes, keys, motion, [&](int phase, size_t done, size_t total) {
        const uint64_t now = plat::monotonic_ns();
        if (done != total && now - shown < 100'000'000ull) return;
        shown = now;
        write_progress(progress_path, phase, done, total);
        // A builder stopped part way keeps what it compiled: the cache is written every minute.
        if (now - saved > 60'000'000'000ull) saved = now, pipeline_cache_save_now();
    });
    pipeline_cache_save_now();
    save_storage::write_whole(std::filesystem::u8path(stamp_path), stamp);
    write_progress(progress_path, 2, 1, 1);
    log("pipeline builder: done in %.1f s", double(plat::monotonic_ns() - t0) / 1e9);
    return 0;
}

}  // namespace nx
