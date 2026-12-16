#include <hustmcl/core/content.h>
#include <hustmcl/core/detail/download_validation.h>
#include <algorithm>
#include <set>
#include <tuple>

namespace hustmcl::core {
namespace {
bool asciiAlnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}
bool asciiDigit(char c) { return c >= '0' && c <= '9'; }
std::string toLowerAscii(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(), [](char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return out;
}
std::string toUpperAscii(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(), [](char c) {
        return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    });
    return out;
}
bool isWindowsReservedStem(std::string_view name) {
    const auto dot = name.find('.');
    const auto stem = toUpperAscii(dot == std::string_view::npos ? name : name.substr(0, dot));
    return stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
        (stem.size() == 4 && (stem.substr(0, 3) == "COM" || stem.substr(0, 3) == "LPT") &&
         stem[3] >= '1' && stem[3] <= '9');
}
bool validFilter(const std::string& s) {
    return s.size() <= 64 && std::all_of(s.begin(), s.end(), [](char c) {
        return asciiAlnum(c) || c == '.' || c == '-' || c == '_';
    });
}
bool validModLoader(const std::string& loader) {
    return loader.empty() || loader == "fabric" || loader == "forge" || loader == "neoforge" || loader == "quilt";
}
bool validPluginLoader(const std::string& loader) {
    return loader.empty() || loader == "paper" || loader == "velocity" || loader == "waterfall";
}
bool endsWithIgnoreCase(std::string_view value, std::string_view suffix) {
    return value.size() > suffix.size() && toLowerAscii(value.substr(value.size() - suffix.size())) == toLowerAscii(suffix);
}
bool allowedFileExtension(std::string_view name, ContentProvider provider, ContentKind kind) {
    switch (kind) {
    case ContentKind::Mod:
    case ContentKind::Plugin:
        return endsWithIgnoreCase(name, ".jar");
    case ContentKind::Modpack:
        if (provider == ContentProvider::Modrinth) return endsWithIgnoreCase(name, ".mrpack");
        return endsWithIgnoreCase(name, ".zip") || endsWithIgnoreCase(name, ".mrpack");
    case ContentKind::ResourcePack:
    case ContentKind::Shader:
        return endsWithIgnoreCase(name, ".zip");
    }
    return false;
}
bool allowedCdnUrl(std::string_view url, ContentProvider provider) {
    if (!validSafeExternalUrl(url, false)) return false;
    switch (provider) {
    case ContentProvider::Modrinth:
        return url.starts_with("https://cdn.modrinth.com/");
    case ContentProvider::CurseForge:
        return url.starts_with("https://edge.forgecdn.net/") ||
               url.starts_with("https://mediafilez.forgecdn.net/") ||
               url.starts_with("https://media.forgecdn.net/");
    case ContentProvider::Hangar:
        return url.starts_with("https://hangarcdn.papermc.io/");
    case ContentProvider::Ftb:
    case ContentProvider::Technic:
        return false;
    }
    return false;
}
bool hasControlChars(std::string_view value) {
    return std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
} // namespace

std::string contentProviderKey(ContentProvider provider) {
    switch (provider) {
    case ContentProvider::Modrinth: return "modrinth";
    case ContentProvider::CurseForge: return "curseforge";
    case ContentProvider::Hangar: return "hangar";
    case ContentProvider::Ftb: return "ftb";
    case ContentProvider::Technic: return "technic";
    }
    return "modrinth";
}

bool providerSupportsKind(ContentProvider provider, ContentKind kind) {
    switch (provider) {
    case ContentProvider::Modrinth:
    case ContentProvider::CurseForge:
        return kind == ContentKind::Mod || kind == ContentKind::Modpack ||
               kind == ContentKind::ResourcePack || kind == ContentKind::Shader;
    case ContentProvider::Hangar:
        return kind == ContentKind::Plugin;
    case ContentProvider::Ftb:
    case ContentProvider::Technic:
        return kind == ContentKind::Modpack;
    }
    return false;
}

bool providerSupportsPopularModpacks(ContentProvider provider) {
    return provider == ContentProvider::Modrinth || provider == ContentProvider::CurseForge ||
           provider == ContentProvider::Ftb || provider == ContentProvider::Technic;
}

bool validContentId(const std::string& id) {
    return validContentId(ContentProvider::Modrinth, id);
}

bool validContentId(ContentProvider provider, const std::string& id) {
    switch (provider) {
    case ContentProvider::Modrinth:
        return id.size() == 8 && std::all_of(id.begin(), id.end(), asciiAlnum);
    case ContentProvider::CurseForge:
    case ContentProvider::Ftb:
        return !id.empty() && id.size() <= 12 && std::all_of(id.begin(), id.end(), asciiDigit) && id != "0";
    case ContentProvider::Hangar:
    case ContentProvider::Technic:
        if (id.empty() || id.size() > 128 || id.front() == '.' || id.back() == '.') return false;
        if (id.find("..") != std::string::npos || isWindowsReservedStem(id)) return false;
        return std::all_of(id.begin(), id.end(), [](char c) {
            return asciiAlnum(c) || c == '-' || c == '_' || c == '.';
        });
    }
    return false;
}

bool validSafeExternalUrl(std::string_view url, bool allowHttp) {
    if (url.empty() || url.size() > 4096) return false;
    std::size_t schemeEnd = 0;
    if (url.starts_with("https://")) {
        schemeEnd = 8;
    } else if (allowHttp && url.starts_with("http://")) {
        schemeEnd = 7;
    } else {
        return false;
    }
    if (std::any_of(url.begin(), url.end(), [](unsigned char c) {
            return c <= 32 || c == 127 || c == '\\' || c == '#' || c == '"' || c == '\'' || c == '<' || c == '>';
        })) {
        return false;
    }
    const auto rest = url.substr(schemeEnd);
    const auto authorityEnd = rest.find_first_of("/?");
    const auto authority = authorityEnd == std::string_view::npos ? rest : rest.substr(0, authorityEnd);
    if (authority.empty() || authority.find('@') != std::string_view::npos) return false;
    const auto colon = authority.find(':');
    const auto host = colon == std::string_view::npos ? authority : authority.substr(0, colon);
    if (host.size() < 3 || host.front() == '.' || host.back() == '.' || host.find('.') == std::string_view::npos ||
        host.find("..") != std::string_view::npos) {
        return false;
    }
    if (!std::all_of(host.begin(), host.end(), [](char c) { return asciiAlnum(c) || c == '.' || c == '-'; })) {
        return false;
    }
    if (colon != std::string_view::npos) {
        const auto port = authority.substr(colon + 1);
        if (port.empty() || port.size() > 5 || !std::all_of(port.begin(), port.end(), asciiDigit)) return false;
    }
    return true;
}

bool validContentQuery(const ContentQuery& q) {
    if (!providerSupportsKind(q.provider, q.kind)) return false;
    if (q.text.size() > 512 || hasControlChars(q.text) || !validFilter(q.gameVersion)) return false;
    bool loaderOk = false;
    switch (q.kind) {
    case ContentKind::Mod:
    case ContentKind::Modpack:
        loaderOk = validModLoader(q.loader);
        break;
    case ContentKind::Plugin:
        loaderOk = validPluginLoader(q.loader);
        break;
    case ContentKind::ResourcePack:
    case ContentKind::Shader:
        loaderOk = q.loader.empty();
        break;
    }
    return loaderOk && q.offset >= 0 && q.offset <= 10000 && q.limit >= 1 && q.limit <= 100;
}

bool validContentFile(const ContentFile& f) {
    return validContentFile(f, ContentProvider::Modrinth, ContentKind::Mod);
}

bool validContentFile(const ContentFile& f, ContentProvider provider, ContentKind kind) {
    const auto& n = f.name;
    if (n.empty() || n.size() > 180 || n.back() == '.' || n.back() == ' ') return false;
    if (!allowedFileExtension(n, provider, kind)) return false;
    if (std::any_of(n.begin(), n.end(), [](unsigned char c) {
            return c < 32 || c == 127 || std::string_view("\\/:*?\"<>|").find(static_cast<char>(c)) != std::string_view::npos;
        })) {
        return false;
    }
    if (isWindowsReservedStem(n)) return false;
    const auto& d = f.download;
    const std::uint64_t maxFileSize = (kind == ContentKind::Modpack ? 1024ULL : 512ULL) * 1024 * 1024;
    if (d.size == 0 || d.size > maxFileSize || !allowedCdnUrl(d.url, provider)) return false;
    if (provider == ContentProvider::Hangar) {
        return detail::validSha256(f.sha256);
    }
    return detail::validSha1(d.sha1);
}

bool contentCompatible(const ContentVersion& v, const ContentQuery& q) {
    if (!validContentQuery(q)) return false;
    if (!q.gameVersion.empty() &&
        std::find(v.gameVersions.begin(), v.gameVersions.end(), q.gameVersion) == v.gameVersions.end()) {
        return false;
    }
    if (!q.loader.empty()) {
        const auto target = toLowerAscii(q.loader);
        const bool matched = std::any_of(v.loaders.begin(), v.loaders.end(), [&](const std::string& item) {
            return toLowerAscii(item) == target;
        });
        if (!matched) return false;
    }
    return true;
}

std::optional<ContentFile> contentDownloadFile(const ContentVersion& v, const ContentQuery& q) {
    if (!validContentId(q.provider, v.id) || !validContentId(q.provider, v.projectId) || !contentCompatible(v, q)) {
        return {};
    }
    const ContentFile* selected = nullptr;
    for (const auto& f : v.files) {
        if (f.primary) {
            if (selected) return {};
            selected = &f;
        }
    }
    if (!selected && v.files.size() == 1) selected = &v.files.front();
    if (!selected || !validContentFile(*selected, q.provider, q.kind)) return {};
    return *selected;
}

bool validPopularModpacksQuery(const PopularModpacksQuery& q) {
    if (q.provider.has_value() && !providerSupportsPopularModpacks(*q.provider)) return false;
    return validFilter(q.gameVersion) && validModLoader(q.loader) &&
           q.limitPerProvider >= 1 && q.limitPerProvider <= 20;
}

std::optional<ContentFile> toPopularModpackContentFile(const PopularModpack& pack) {
    if (!providerSupportsPopularModpacks(pack.provider)) return {};
    if (!validContentId(pack.provider, pack.id) || !validContentId(pack.provider, pack.versionId)) return {};
    ContentFile file;
    file.name = pack.fileName;
    file.download = {pack.downloadUrl, pack.sha1, pack.fileSize};
    file.primary = true;
    if (!validContentFile(file, pack.provider, ContentKind::Modpack)) return {};
    return file;
}

bool validPopularModpack(const PopularModpack& pack) {
    if (!providerSupportsPopularModpacks(pack.provider)) return false;
    if (!validContentId(pack.provider, pack.id)) return false;
    if (pack.title.empty() || pack.title.size() > 256 || hasControlChars(pack.title)) return false;
    if (pack.description.size() > 4096 || hasControlChars(pack.description)) return false;
    if (!validSafeExternalUrl(pack.downloadUrl, pack.provider == ContentProvider::Technic)) return false;
    if (!pack.pageUrl.empty() && !validSafeExternalUrl(pack.pageUrl, false)) return false;
    if (pack.directDownloadSupported) {
        if (!toPopularModpackContentFile(pack).has_value()) return false;
    }
    if (pack.importSupported) {
        if (!pack.directDownloadSupported || pack.provider != ContentProvider::Modrinth ||
            !endsWithIgnoreCase(pack.fileName, ".mrpack")) {
            return false;
        }
    }
    return true;
}

std::vector<PopularModpack> rankPopularModpacks(std::vector<PopularModpack> items,
                                                const PopularModpacksQuery& query) {
    if (!validPopularModpacksQuery(query)) return {};
    std::vector<PopularModpack> filtered;
    std::set<std::pair<ContentProvider, std::string>> seen;
    const auto wantedLoader = toLowerAscii(query.loader);
    for (auto& item : items) {
        if (!validPopularModpack(item)) continue;
        if (query.provider.has_value() && item.provider != *query.provider) continue;
        if (!query.gameVersion.empty() &&
            std::find(item.gameVersions.begin(), item.gameVersions.end(), query.gameVersion) == item.gameVersions.end()) {
            continue;
        }
        if (!wantedLoader.empty()) {
            const bool hasLoader = std::any_of(item.loaders.begin(), item.loaders.end(), [&](const std::string& value) {
                return toLowerAscii(value) == wantedLoader;
            });
            if (!hasLoader) continue;
        }
        if (!seen.emplace(item.provider, item.id).second) continue;
        filtered.push_back(std::move(item));
    }
    std::stable_sort(filtered.begin(), filtered.end(), [](const PopularModpack& a, const PopularModpack& b) {
        if (a.downloads != b.downloads) return a.downloads > b.downloads;
        return std::tie(a.provider, a.id) < std::tie(b.provider, b.id);
    });
    return filtered;
}
} // namespace hustmcl::core
