// Which links of GitHub's answer about a release the launcher takes (desktop.cpp): the project's own repository only,
// never upstream's (Nycolazs/ACNHRecomp, now Nycolazs/ProjectDodo), whose packages have the same names.
#pragma once

#include <string_view>

// Whether url is https://github.com/ProjectHorizons/Horizons/<path>...: the exact prefix, with nothing in the rest that
// leads out of it ("..", or a % that may hide one).
inline bool is_project_url(std::string_view url, std::string_view path = "") {
    if (url.find("..") != std::string_view::npos || url.find('%') != std::string_view::npos) return false;
    constexpr std::string_view repo = "https://github.com/ProjectHorizons/Horizons/";
    return url.substr(0, repo.size()) == repo && url.substr(repo.size(), path.size()) == path;
}
