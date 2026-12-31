// The release links the launcher accepts (launcher/update_url.h).
#include <cstdio>

#include "update_url.h"

static int g_failed = 0;

static void expect(bool want, const char* url, const char* path = "") {
    if (is_project_url(url, path) == want) return;
    std::fprintf(stderr, "FAIL: %s (%s) should be %s\n", url, path, want ? "accepted" : "refused");
    g_failed++;
}

int main() {
    const char* dl = "releases/download/";
    const char* file = "https://github.com/ProjectHorizons/Horizons/releases/download/v1.0.0/ProjectHorizons-v1.0.0-linux-x64.tar.gz";
    // the repository: the release's page and its files
    expect(true, "https://github.com/ProjectHorizons/Horizons/releases/tag/v1.0.0");
    expect(true, file, dl);
    // a page is not a release's file
    expect(false, "https://github.com/ProjectHorizons/Horizons/releases/tag/v1.0.0", dl);
    expect(false, "https://github.com/ProjectHorizons/Horizons/releases/download", dl);
    for (const char* path : {"", dl}) {
        expect(false, "", path);
        // upstream's repository, under both its names: its packages have the same names as ours
        expect(false, "https://github.com/Nycolazs/ACNHRecomp/releases/download/v0.12.1/ProjectHorizons-v0.12.1-linux-x64.tar.gz", path);
        expect(false, "https://github.com/Nycolazs/ProjectDodo/releases/download/v0.12.1/ProjectHorizons-v0.12.1-linux-x64.tar.gz", path);
        expect(false, "https://github.com/Nycolazs/ProjectDodo/releases/tag/v0.12.1", path);
        // other owners and repositories, look-alikes, another case
        expect(false, "https://github.com/evil/Horizons/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons2/Horizons/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons/Other/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons/Horizons2/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons/Horizons.evil/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons/Horizons-evil/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/projecthorizons/horizons/releases/download/v1/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons/Horizons", path);
        // other schemes and hosts, a user name that looks like the host, the prefix further on
        expect(false, "http://github.com/ProjectHorizons/Horizons/releases/download/v1/a.zip", path);
        expect(false, "https://github.com@evil/", path);
        expect(false, "https://github.com@evil/ProjectHorizons/Horizons/releases/download/v1/a.zip", path);
        expect(false, "https://github.com.evil/ProjectHorizons/Horizons/releases/download/v1/a.zip", path);
        expect(false, " https://github.com/ProjectHorizons/Horizons/releases/download/v1/a.zip", path);
        expect(false, "https://evil/?https://github.com/ProjectHorizons/Horizons/releases/download/v1/a.zip", path);
        // out of the repository again
        expect(false, "https://github.com/ProjectHorizons/Horizons/releases/download/../../../../evil/a.zip", path);
        expect(false, "https://github.com/ProjectHorizons/Horizons/releases/download/%2e%2e/a.zip", path);
    }
    if (!g_failed) std::puts("update_url: ok");
    return g_failed ? 1 : 0;
}
