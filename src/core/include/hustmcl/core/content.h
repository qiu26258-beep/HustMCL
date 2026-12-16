#pragma once
#include <hustmcl/core/launch_plan.h>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hustmcl::core {
enum class ContentProvider { Modrinth, CurseForge, Hangar, Ftb, Technic };
enum class ContentKind { Mod, Modpack, ResourcePack, Shader, Plugin };
enum class ContentSort { Relevance, Downloads, Updated };
enum class DownloadLinkKind { DirectArchive, ManifestApi, ProjectPage };

struct ContentQuery {
    std::string text, gameVersion, loader;
    int offset = 0;
    int limit = 20;
    ContentProvider provider = ContentProvider::Modrinth;
    ContentKind kind = ContentKind::Mod;
    ContentSort sort = ContentSort::Relevance;
};
struct ContentProject {
    ContentProvider provider = ContentProvider::Modrinth;
    std::string id, slug, title, description;
    std::uint64_t downloads = 0;
    ContentKind kind = ContentKind::Mod;
    std::string pageUrl;
    std::string latestVersionId;
};
struct ContentPage {
    std::vector<ContentProject> projects;
    int offset = 0, limit = 20, total = 0;
};
struct ContentFile {
    std::string name;
    DownloadDescriptor download;
    bool primary = false;
    std::string sha256;
};
struct ContentDependency {
    std::string projectId, versionId, type;
};
struct ContentVersion {
    std::string id, projectId, name, number, releaseType;
    std::vector<std::string> gameVersions, loaders;
    std::vector<ContentFile> files;
    std::vector<ContentDependency> dependencies;
    ContentProvider provider = ContentProvider::Modrinth;
    std::string downloadUrl;
    DownloadLinkKind linkKind = DownloadLinkKind::DirectArchive;
    std::string pageUrl;
};

struct PopularModpacksQuery {
    std::optional<ContentProvider> provider;
    std::string gameVersion;
    std::string loader;
    int limitPerProvider = 8;
};
struct PopularModpack {
    ContentProvider provider = ContentProvider::Modrinth;
    std::string id;
    std::string slug;
    std::string title;
    std::string description;
    std::uint64_t downloads = 0;
    std::string versionId;
    std::string versionName;
    std::vector<std::string> gameVersions;
    std::vector<std::string> loaders;
    std::string downloadUrl;
    DownloadLinkKind linkKind = DownloadLinkKind::DirectArchive;
    std::string fileName;
    std::string sha1;
    std::uint64_t fileSize = 0;
    std::string pageUrl;
    bool directDownloadSupported = false;
    bool importSupported = false;
};

[[nodiscard]] std::string contentProviderKey(ContentProvider provider);
[[nodiscard]] bool providerSupportsKind(ContentProvider provider, ContentKind kind);
[[nodiscard]] bool providerSupportsPopularModpacks(ContentProvider provider);
[[nodiscard]] bool validContentId(const std::string& id);
[[nodiscard]] bool validContentId(ContentProvider provider, const std::string& id);
[[nodiscard]] bool validSafeExternalUrl(std::string_view url, bool allowHttp = false);
[[nodiscard]] bool validContentQuery(const ContentQuery& query);
[[nodiscard]] bool validContentFile(const ContentFile& file);
[[nodiscard]] bool validContentFile(const ContentFile& file, ContentProvider provider, ContentKind kind);
[[nodiscard]] bool contentCompatible(const ContentVersion& version, const ContentQuery& query);
// Select an explicit primary file, or the sole file. Ambiguous files are rejected.
[[nodiscard]] std::optional<ContentFile> contentDownloadFile(const ContentVersion& version, const ContentQuery& query);

[[nodiscard]] bool validPopularModpacksQuery(const PopularModpacksQuery& query);
[[nodiscard]] std::optional<ContentFile> toPopularModpackContentFile(const PopularModpack& pack);
[[nodiscard]] bool validPopularModpack(const PopularModpack& pack);
[[nodiscard]] std::vector<PopularModpack> rankPopularModpacks(std::vector<PopularModpack> items,
                                                              const PopularModpacksQuery& query);
} // namespace hustmcl::core
