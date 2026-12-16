#include <hustmcl/services/curseforge_content.h>
#include "market_http.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

namespace hustmcl::services {
using namespace application;
namespace {
constexpr int kMinecraftGameId = 432;

bool integer(const QJsonValue& v, double maximum) {
    return v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= 0 &&
           v.toDouble() <= maximum && std::floor(v.toDouble()) == v.toDouble();
}
std::string idString(const QJsonValue& v) {
    if (!integer(v, 999999999999.0) || v.toDouble() < 1) return {};
    return QString::number(static_cast<quint64>(v.toDouble())).toStdString();
}
int classIdForKind(core::ContentKind kind) {
    switch (kind) {
    case core::ContentKind::Mod: return 6;
    case core::ContentKind::Modpack: return 4471;
    case core::ContentKind::ResourcePack: return 12;
    case core::ContentKind::Shader: return 6552;
    case core::ContentKind::Plugin: return 0;
    }
    return 0;
}
int modLoaderType(const std::string& loader) {
    if (loader == "forge") return 1;
    if (loader == "fabric") return 4;
    if (loader == "quilt") return 5;
    if (loader == "neoforge") return 6;
    return 0;
}
int sortFieldFor(core::ContentSort sort) {
    switch (sort) {
    case core::ContentSort::Relevance: return 2; // Popularity
    case core::ContentSort::Downloads: return 6; // TotalDownloads
    case core::ContentSort::Updated: return 3;   // LastUpdated
    }
    return 2;
}
std::string releaseTypeString(int code) {
    if (code == 1) return "release";
    if (code == 2) return "beta";
    if (code == 3) return "alpha";
    return "release";
}
std::string extractSha1(const QJsonArray& hashes) {
    for (const auto& entry : hashes) {
        if (!entry.isObject()) continue;
        const auto obj = entry.toObject();
        if (obj.value(QLatin1String("algo")).toInt() == 1 && obj.value(QLatin1String("value")).isString()) {
            return obj.value(QLatin1String("value")).toString().trimmed().toLower().toStdString();
        }
    }
    return {};
}
void splitGameVersionsAndLoaders(const QJsonArray& tags, std::vector<std::string>& gameVersions,
                                 std::vector<std::string>& loaders) {
    for (const auto& item : tags) {
        if (!item.isString()) continue;
        const auto raw = item.toString().trimmed();
        if (raw.isEmpty() || raw.size() > 64) continue;
        const auto lower = raw.toLower().toStdString();
        if (lower == "fabric" || lower == "forge" || lower == "neoforge" || lower == "quilt") {
            if (std::find(loaders.begin(), loaders.end(), lower) == loaders.end()) loaders.push_back(lower);
        } else if (lower != "client" && lower != "server" &&
                   !lower.starts_with("java ") && raw.at(0).isDigit()) {
            const auto val = raw.toStdString();
            if (std::find(gameVersions.begin(), gameVersions.end(), val) == gameVersions.end()) {
                gameVersions.push_back(val);
            }
        }
    }
}
std::optional<core::ContentVersion> parseFileObject(const QJsonObject& obj, const std::string& expectedProjectId,
                                                    core::ContentKind kind, const std::string& projectPageUrl) {
    const auto fileId = idString(obj.value(QLatin1String("id")));
    const auto modId = idString(obj.value(QLatin1String("modId")));
    if (!core::validContentId(core::ContentProvider::CurseForge, fileId)) return std::nullopt;
    if (!expectedProjectId.empty() && !modId.empty() && modId != expectedProjectId) return std::nullopt;
    const auto fileName = obj.value(QLatin1String("fileName")).toString().trimmed().toUtf8().toStdString();
    const auto displayName = obj.value(QLatin1String("displayName")).toString().trimmed().toUtf8().toStdString();
    if (fileName.empty() || fileName.size() > 180) return std::nullopt;

    core::ContentVersion v;
    v.id = fileId;
    v.projectId = expectedProjectId.empty() ? modId : expectedProjectId;
    v.name = displayName.empty() ? fileName : displayName;
    v.number = fileName;
    v.releaseType = releaseTypeString(obj.value(QLatin1String("releaseType")).toInt(1));
    v.provider = core::ContentProvider::CurseForge;
    v.pageUrl = projectPageUrl;
    if (obj.value(QLatin1String("gameVersions")).isArray()) {
        splitGameVersionsAndLoaders(obj.value(QLatin1String("gameVersions")).toArray(), v.gameVersions, v.loaders);
    }

    const auto downloadUrl = obj.value(QLatin1String("downloadUrl")).toString().trimmed().toUtf8().toStdString();
    const auto sizeVal = obj.value(QLatin1String("fileLength"));
    const std::uint64_t size = integer(sizeVal, 512.0 * 1024 * 1024) ? static_cast<std::uint64_t>(sizeVal.toDouble()) : 0;
    const auto sha1 = obj.value(QLatin1String("hashes")).isArray()
                          ? extractSha1(obj.value(QLatin1String("hashes")).toArray())
                          : std::string{};

    if (!downloadUrl.empty()) {
        core::ContentFile f;
        f.name = fileName;
        f.download = {downloadUrl, sha1, size};
        f.primary = true;
        if (core::validContentFile(f, core::ContentProvider::CurseForge, kind)) {
            v.files.push_back(std::move(f));
            v.downloadUrl = downloadUrl;
            v.linkKind = core::DownloadLinkKind::DirectArchive;
        } else if (core::validSafeExternalUrl(downloadUrl, false)) {
            v.downloadUrl = downloadUrl;
            v.linkKind = core::DownloadLinkKind::DirectArchive;
        }
    } else if (core::validSafeExternalUrl(projectPageUrl, false)) {
        // Respect author opt-out of third-party CDN distribution: never fabricate forgecdn URLs.
        v.downloadUrl = projectPageUrl;
        v.linkKind = core::DownloadLinkKind::ProjectPage;
    }

    if (obj.value(QLatin1String("dependencies")).isArray()) {
        for (const auto& depVal : obj.value(QLatin1String("dependencies")).toArray()) {
            if (!depVal.isObject()) continue;
            const auto depObj = depVal.toObject();
            const auto depId = idString(depObj.value(QLatin1String("modId")));
            if (depId.empty()) continue;
            const int rel = depObj.value(QLatin1String("relationType")).toInt();
            std::string type = "optional";
            if (rel == 3) type = "required";
            else if (rel == 5) type = "incompatible";
            else if (rel == 1) type = "embedded";
            v.dependencies.push_back({depId, {}, type});
        }
    }
    return v;
}
} // namespace

QString CurseForgeContentSource::apiKeyFromEnvironment() {
    return qEnvironmentVariable("HUSTMCL_CURSEFORGE_API_KEY").trimmed();
}

ContentResult<core::ContentPage> parseCurseForgeSearch(const QByteArray& bytes, core::ContentKind expectedKind) {
    if (classIdForKind(expectedKind) == 0 || bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (!root.value(QLatin1String("data")).isArray() || !root.value(QLatin1String("pagination")).isObject()) {
        return ContentError::InvalidResponse;
    }
    const auto pag = root.value(QLatin1String("pagination")).toObject();
    if (!integer(pag.value(QLatin1String("index")), 10000) ||
        !integer(pag.value(QLatin1String("pageSize")), 100) || pag.value(QLatin1String("pageSize")).toInt() < 1 ||
        !integer(pag.value(QLatin1String("totalCount")), 2147483647)) {
        return ContentError::InvalidResponse;
    }
    core::ContentPage page;
    page.offset = pag.value(QLatin1String("index")).toInt();
    page.limit = pag.value(QLatin1String("pageSize")).toInt();
    page.total = pag.value(QLatin1String("totalCount")).toInt();
    QSet<QString> ids;
    for (const auto& item : root.value(QLatin1String("data")).toArray()) {
        if (!item.isObject()) return ContentError::InvalidResponse;
        const auto obj = item.toObject();
        const auto id = idString(obj.value(QLatin1String("id")));
        const auto slug = obj.value(QLatin1String("slug")).toString().trimmed().toUtf8().toStdString();
        const auto title = obj.value(QLatin1String("name")).toString().trimmed().toUtf8().toStdString();
        const auto desc = obj.value(QLatin1String("summary")).toString().trimmed().toUtf8().toStdString();
        if (!core::validContentId(core::ContentProvider::CurseForge, id) || slug.empty() || slug.size() > 128 ||
            title.empty() || title.size() > 256 || desc.size() > 4096 ||
            !integer(obj.value(QLatin1String("downloadCount")), 9007199254740991.0) ||
            ids.contains(QString::fromStdString(id))) {
            return ContentError::InvalidResponse;
        }
        ids.insert(QString::fromStdString(id));
        core::ContentProject project;
        project.provider = core::ContentProvider::CurseForge;
        project.id = id;
        project.slug = slug;
        project.title = title;
        project.description = desc;
        project.downloads = static_cast<std::uint64_t>(obj.value(QLatin1String("downloadCount")).toDouble());
        project.kind = expectedKind;
        const auto links = obj.value(QLatin1String("links")).toObject();
        const auto webUrl = links.value(QLatin1String("websiteUrl")).toString().trimmed().toUtf8().toStdString();
        if (core::validSafeExternalUrl(webUrl, false)) project.pageUrl = webUrl;
        page.projects.push_back(std::move(project));
    }
    if (static_cast<int>(page.projects.size()) > page.limit) return ContentError::InvalidResponse;
    return page;
}

ContentResult<std::vector<core::ContentVersion>> parseCurseForgeFiles(const QByteArray& bytes,
                                                                      const std::string& projectId,
                                                                      core::ContentKind kind,
                                                                      const std::string& projectPageUrl) {
    if (bytes.size() > detail::kMaxMarketBody || !core::validContentId(core::ContentProvider::CurseForge, projectId)) {
        return ContentError::InvalidResponse;
    }
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject() || !doc.object().value(QLatin1String("data")).isArray()) return ContentError::InvalidResponse;
    const auto arr = doc.object().value(QLatin1String("data")).toArray();
    if (arr.size() > 200) return ContentError::InvalidResponse;
    std::vector<core::ContentVersion> versions;
    QSet<QString> seen;
    for (const auto& item : arr) {
        if (!item.isObject()) return ContentError::InvalidResponse;
        auto parsed = parseFileObject(item.toObject(), projectId, kind, projectPageUrl);
        if (!parsed) continue;
        const auto key = QString::fromStdString(parsed->id);
        if (seen.contains(key)) continue;
        seen.insert(key);
        versions.push_back(std::move(*parsed));
    }
    return versions;
}

ContentResult<std::vector<core::PopularModpack>> parseCurseForgePopularModpacks(const QByteArray& bytes) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject() || !doc.object().value(QLatin1String("data")).isArray()) return ContentError::InvalidResponse;
    std::vector<core::PopularModpack> packs;
    for (const auto& item : doc.object().value(QLatin1String("data")).toArray()) {
        if (!item.isObject()) return ContentError::InvalidResponse;
        const auto obj = item.toObject();
        const auto id = idString(obj.value(QLatin1String("id")));
        const auto slug = obj.value(QLatin1String("slug")).toString().trimmed().toUtf8().toStdString();
        const auto title = obj.value(QLatin1String("name")).toString().trimmed().toUtf8().toStdString();
        const auto desc = obj.value(QLatin1String("summary")).toString().trimmed().toUtf8().toStdString();
        if (!core::validContentId(core::ContentProvider::CurseForge, id) || title.empty()) continue;
        const auto webUrl = obj.value(QLatin1String("links")).toObject().value(QLatin1String("websiteUrl")).toString().trimmed().toUtf8().toStdString();
        const std::string pageUrl = core::validSafeExternalUrl(webUrl, false)
                                        ? webUrl
                                        : ("https://www.curseforge.com/minecraft/modpacks/" + slug);

        std::optional<core::ContentVersion> chosen;
        if (obj.value(QLatin1String("latestFiles")).isArray()) {
            for (const auto& fval : obj.value(QLatin1String("latestFiles")).toArray()) {
                if (!fval.isObject()) continue;
                auto parsed = parseFileObject(fval.toObject(), id, core::ContentKind::Modpack, pageUrl);
                if (!parsed) continue;
                if (!chosen || (chosen->files.empty() && !parsed->files.empty())) {
                    chosen = std::move(parsed);
                    if (!chosen->files.empty()) break;
                }
            }
        }
        core::PopularModpack pack;
        pack.provider = core::ContentProvider::CurseForge;
        pack.id = id;
        pack.slug = slug;
        pack.title = title;
        pack.description = desc;
        pack.downloads = integer(obj.value(QLatin1String("downloadCount")), 9007199254740991.0)
                             ? static_cast<std::uint64_t>(obj.value(QLatin1String("downloadCount")).toDouble())
                             : 0;
        pack.pageUrl = pageUrl;
        if (chosen) {
            pack.versionId = chosen->id;
            pack.versionName = chosen->name;
            pack.gameVersions = chosen->gameVersions;
            pack.loaders = chosen->loaders;
            if (!chosen->files.empty()) {
                const auto& cf = chosen->files.front();
                pack.downloadUrl = cf.download.url;
                pack.linkKind = core::DownloadLinkKind::DirectArchive;
                pack.fileName = cf.name;
                pack.sha1 = cf.download.sha1;
                pack.fileSize = cf.download.size;
                pack.directDownloadSupported = true;
            } else {
                pack.downloadUrl = chosen->downloadUrl.empty() ? pageUrl : chosen->downloadUrl;
                pack.linkKind = chosen->downloadUrl.empty() ? core::DownloadLinkKind::ProjectPage : chosen->linkKind;
            }
        } else {
            pack.downloadUrl = pageUrl;
            pack.linkKind = core::DownloadLinkKind::ProjectPage;
        }
        if (core::validPopularModpack(pack)) packs.push_back(std::move(pack));
    }
    return packs;
}

CurseForgeContentSource::CurseForgeContentSource(Options options, QObject* parent)
    : QObject(parent), options_(std::move(options)), http_(std::make_unique<detail::MarketHttpClient>(this)) {}

CurseForgeContentSource::~CurseForgeContentSource() = default;

void CurseForgeContentSource::get(const QString& id, const QUrl& url, std::function<void(ContentResult<QByteArray>)> done) {
    const auto key = options_.apiKey.trimmed();
    if (key.isEmpty()) {
        done(ContentError::ApiKeyRequired);
        return;
    }
    if (!detail::allowedMarketBase(options_.base, QUrl(QStringLiteral("https://api.curseforge.com/v1/")), options_.allowLoopbackHttp)) {
        done(ContentError::InvalidRequest);
        return;
    }
    const QVector<QPair<QByteArray, QByteArray>> headers{{QByteArray("x-api-key"), key.toUtf8()}};
    http_->get(id, url, options_.timeoutMs, headers, true, std::move(done));
}

void CurseForgeContentSource::search(const QString& id, const core::ContentQuery& q,
                                     std::function<void(ContentResult<core::ContentPage>)> done) {
    if (q.provider != core::ContentProvider::CurseForge || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QStringLiteral("mods/search")));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("gameId"), QString::number(kMinecraftGameId));
    query.addQueryItem(QStringLiteral("classId"), QString::number(classIdForKind(q.kind)));
    query.addQueryItem(QStringLiteral("index"), QString::number(q.offset));
    query.addQueryItem(QStringLiteral("pageSize"), QString::number(std::min(q.limit, 50)));
    query.addQueryItem(QStringLiteral("sortField"), QString::number(sortFieldFor(q.sort)));
    query.addQueryItem(QStringLiteral("sortOrder"), QStringLiteral("desc"));
    if (!q.text.empty()) query.addQueryItem(QStringLiteral("searchFilter"), QString::fromStdString(q.text));
    if (!q.gameVersion.empty()) query.addQueryItem(QStringLiteral("gameVersion"), QString::fromStdString(q.gameVersion));
    if (const int ml = modLoaderType(q.loader); ml != 0) query.addQueryItem(QStringLiteral("modLoaderType"), QString::number(ml));
    url.setQuery(query);
    const auto kind = q.kind;
    get(id, url, [kind, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) done(*err);
        else done(parseCurseForgeSearch(std::get<QByteArray>(result), kind));
    });
}

void CurseForgeContentSource::versions(const QString& id, const std::string& projectId, const core::ContentQuery& q,
                                       std::function<void(ContentResult<std::vector<core::ContentVersion>>)> done) {
    if (q.provider != core::ContentProvider::CurseForge ||
        !core::validContentId(core::ContentProvider::CurseForge, projectId) || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QString::fromStdString("mods/" + projectId + "/files")));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("pageSize"), QStringLiteral("50"));
    if (!q.gameVersion.empty()) query.addQueryItem(QStringLiteral("gameVersion"), QString::fromStdString(q.gameVersion));
    if (const int ml = modLoaderType(q.loader); ml != 0) query.addQueryItem(QStringLiteral("modLoaderType"), QString::number(ml));
    url.setQuery(query);
    const auto kind = q.kind;
    const auto pageUrl = std::string("https://www.curseforge.com/projects/") + projectId;
    get(id, url, [projectId, kind, pageUrl, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) done(*err);
        else done(parseCurseForgeFiles(std::get<QByteArray>(result), projectId, kind, pageUrl));
    });
}

void CurseForgeContentSource::fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                                                   std::function<void(ContentResult<std::vector<core::PopularModpack>>)> done) {
    if (operationId.isEmpty() || !core::validPopularModpacksQuery(query)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QStringLiteral("mods/search")));
    QUrlQuery uq;
    uq.addQueryItem(QStringLiteral("gameId"), QString::number(kMinecraftGameId));
    uq.addQueryItem(QStringLiteral("classId"), QString::number(classIdForKind(core::ContentKind::Modpack)));
    uq.addQueryItem(QStringLiteral("sortField"), QStringLiteral("2"));
    uq.addQueryItem(QStringLiteral("sortOrder"), QStringLiteral("desc"));
    uq.addQueryItem(QStringLiteral("index"), QStringLiteral("0"));
    uq.addQueryItem(QStringLiteral("pageSize"), QString::number(query.limitPerProvider));
    if (!query.gameVersion.empty()) uq.addQueryItem(QStringLiteral("gameVersion"), QString::fromStdString(query.gameVersion));
    if (const int ml = modLoaderType(query.loader); ml != 0) uq.addQueryItem(QStringLiteral("modLoaderType"), QString::number(ml));
    url.setQuery(uq);
    get(operationId, url, [done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) done(*err);
        else done(parseCurseForgePopularModpacks(std::get<QByteArray>(result)));
    });
}

void CurseForgeContentSource::cancel(const QString& id) {
    http_->cancelPrefix(id);
}

} // namespace hustmcl::services
