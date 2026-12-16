#include <hustmcl/services/hangar_content.h>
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
bool integer(const QJsonValue& v, double maximum) {
    return v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= 0 &&
           v.toDouble() <= maximum && std::floor(v.toDouble()) == v.toDouble();
}
QString platformParam(const std::string& loader) {
    if (loader == "paper") return QStringLiteral("PAPER");
    if (loader == "velocity") return QStringLiteral("VELOCITY");
    if (loader == "waterfall") return QStringLiteral("WATERFALL");
    return {};
}
std::string releaseTypeFromChannel(const QString& channel) {
    const auto lower = channel.trimmed().toLower();
    if (lower == QLatin1String("release")) return "release";
    if (lower == QLatin1String("beta")) return "beta";
    return "alpha";
}
} // namespace

ContentResult<core::ContentPage> parseHangarSearch(const QByteArray& bytes) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (!root.value(QLatin1String("result")).isArray() || !root.value(QLatin1String("pagination")).isObject()) {
        return ContentError::InvalidResponse;
    }
    const auto pag = root.value(QLatin1String("pagination")).toObject();
    if (!integer(pag.value(QLatin1String("offset")), 10000) ||
        !integer(pag.value(QLatin1String("limit")), 100) || pag.value(QLatin1String("limit")).toInt() < 1 ||
        !integer(pag.value(QLatin1String("count")), 2147483647)) {
        return ContentError::InvalidResponse;
    }
    core::ContentPage page;
    page.offset = pag.value(QLatin1String("offset")).toInt();
    page.limit = pag.value(QLatin1String("limit")).toInt();
    page.total = pag.value(QLatin1String("count")).toInt();
    QSet<QString> ids;
    for (const auto& item : root.value(QLatin1String("result")).toArray()) {
        if (!item.isObject()) return ContentError::InvalidResponse;
        const auto obj = item.toObject();
        const auto ns = obj.value(QLatin1String("namespace")).toObject();
        const auto owner = ns.value(QLatin1String("owner")).toString().trimmed().toUtf8().toStdString();
        const auto slug = ns.value(QLatin1String("slug")).toString().trimmed().toUtf8().toStdString();
        const auto title = obj.value(QLatin1String("name")).toString().trimmed().toUtf8().toStdString();
        const auto desc = obj.value(QLatin1String("description")).toString().trimmed().toUtf8().toStdString();
        const auto stats = obj.value(QLatin1String("stats")).toObject();
        if (!core::validContentId(core::ContentProvider::Hangar, slug) || owner.empty() || title.empty() ||
            title.size() > 256 || desc.size() > 4096 || ids.contains(QString::fromStdString(slug))) {
            return ContentError::InvalidResponse;
        }
        ids.insert(QString::fromStdString(slug));
        core::ContentProject project;
        project.provider = core::ContentProvider::Hangar;
        project.id = slug;
        project.slug = owner + "/" + slug;
        project.title = title;
        project.description = desc;
        project.downloads = integer(stats.value(QLatin1String("downloads")), 9007199254740991.0)
                                ? static_cast<std::uint64_t>(stats.value(QLatin1String("downloads")).toDouble())
                                : 0;
        project.kind = core::ContentKind::Plugin;
        project.pageUrl = "https://hangar.papermc.io/" + owner + "/" + slug;
        page.projects.push_back(std::move(project));
    }
    if (static_cast<int>(page.projects.size()) > page.limit) return ContentError::InvalidResponse;
    return page;
}

ContentResult<std::vector<core::ContentVersion>> parseHangarVersions(const QByteArray& bytes,
                                                                     const std::string& projectId,
                                                                     const std::string& preferredLoader,
                                                                     const std::string& gameVersion) {
    if (bytes.size() > detail::kMaxMarketBody || !core::validContentId(core::ContentProvider::Hangar, projectId)) {
        return ContentError::InvalidResponse;
    }
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject() || !doc.object().value(QLatin1String("result")).isArray()) return ContentError::InvalidResponse;
    const auto arr = doc.object().value(QLatin1String("result")).toArray();
    if (arr.size() > 200) return ContentError::InvalidResponse;

    const auto wantedPlatform = platformParam(preferredLoader);
    std::vector<core::ContentVersion> versions;
    QSet<QString> seen;
    for (const auto& item : arr) {
        if (!item.isObject()) return ContentError::InvalidResponse;
        const auto obj = item.toObject();
        const auto idVal = obj.value(QLatin1String("id"));
        if (!integer(idVal, 999999999999.0) || idVal.toDouble() < 1) continue;
        const auto versionId = QString::number(static_cast<quint64>(idVal.toDouble())).toStdString();
        const auto name = obj.value(QLatin1String("name")).toString().trimmed().toUtf8().toStdString();
        if (name.empty() || seen.contains(QString::fromStdString(versionId))) continue;
        seen.insert(QString::fromStdString(versionId));

        core::ContentVersion v;
        v.id = versionId;
        v.projectId = projectId;
        v.name = name;
        v.number = name;
        v.provider = core::ContentProvider::Hangar;
        v.releaseType = releaseTypeFromChannel(obj.value(QLatin1String("channel")).toObject().value(QLatin1String("name")).toString());

        const auto platDeps = obj.value(QLatin1String("platformDependencies")).toObject();
        const auto downloads = obj.value(QLatin1String("downloads")).toObject();
        QString selected;
        for (const auto& plat : {QStringLiteral("PAPER"), QStringLiteral("VELOCITY"), QStringLiteral("WATERFALL")}) {
            if (!wantedPlatform.isEmpty() && plat != wantedPlatform) continue;
            if (!downloads.value(plat).isObject()) continue;
            const auto supported = platDeps.value(plat).toArray();
            if (!gameVersion.empty() && !supported.contains(QString::fromStdString(gameVersion))) continue;
            const auto dl = downloads.value(plat).toObject();
            const auto downloadUrl = dl.value(QLatin1String("downloadUrl")).toString().trimmed().toUtf8().toStdString();
            const auto externalUrl = dl.value(QLatin1String("externalUrl")).toString().trimmed().toUtf8().toStdString();
            const auto fileInfo = dl.value(QLatin1String("fileInfo")).toObject();
            if (!downloadUrl.empty() && !fileInfo.isEmpty()) {
                core::ContentFile f;
                f.name = fileInfo.value(QLatin1String("name")).toString().trimmed().toUtf8().toStdString();
                const auto sizeVal = fileInfo.value(QLatin1String("sizeBytes"));
                const std::uint64_t size = integer(sizeVal, 512.0 * 1024 * 1024) ? static_cast<std::uint64_t>(sizeVal.toDouble()) : 0;
                f.download = {downloadUrl, {}, size};
                f.sha256 = fileInfo.value(QLatin1String("sha256Hash")).toString().trimmed().toLower().toStdString();
                f.primary = true;
                if (core::validContentFile(f, core::ContentProvider::Hangar, core::ContentKind::Plugin)) {
                    selected = plat;
                    v.files.push_back(std::move(f));
                    v.downloadUrl = downloadUrl;
                    v.linkKind = core::DownloadLinkKind::DirectArchive;
                    break;
                }
            }
            if (v.downloadUrl.empty() && core::validSafeExternalUrl(externalUrl, false)) {
                selected = plat;
                v.downloadUrl = externalUrl;
                v.linkKind = core::DownloadLinkKind::ProjectPage;
            }
        }

        if (selected.isEmpty()) continue;
        v.loaders.push_back(selected.toLower().toStdString());
        for (const auto& ver : platDeps.value(selected).toArray()) {
            if (ver.isString()) v.gameVersions.push_back(ver.toString().trimmed().toStdString());
        }
        const auto plugDeps = obj.value(QLatin1String("pluginDependencies")).toObject();
        QSet<QString> seenDeps;
        for (auto it = plugDeps.begin(); it != plugDeps.end(); ++it) {
            if (it.key() != selected || !it.value().isArray()) continue;
            for (const auto& dval : it.value().toArray()) {
                if (!dval.isObject()) continue;
                const auto dobj = dval.toObject();
                const auto depName = dobj.value(QLatin1String("name")).toString().trimmed();
                if (depName.isEmpty() || seenDeps.contains(depName)) continue;
                seenDeps.insert(depName);
                v.dependencies.push_back({depName.toUtf8().toStdString(), {},
                                          dobj.value(QLatin1String("required")).toBool() ? "required" : "optional"});
            }
        }
        versions.push_back(std::move(v));
    }
    return versions;
}

HangarContentSource::HangarContentSource(Options options, QObject* parent)
    : QObject(parent), options_(std::move(options)), http_(std::make_unique<detail::MarketHttpClient>(this)) {}

HangarContentSource::~HangarContentSource() = default;

void HangarContentSource::get(const QString& id, const QUrl& url, std::function<void(ContentResult<QByteArray>)> done) {
    if (!detail::allowedMarketBase(options_.base, QUrl(QStringLiteral("https://hangar.papermc.io/api/v1/")), options_.allowLoopbackHttp)) {
        done(ContentError::InvalidRequest);
        return;
    }
    http_->get(id, url, options_.timeoutMs, {}, false, std::move(done));
}

void HangarContentSource::search(const QString& id, const core::ContentQuery& q,
                                 std::function<void(ContentResult<core::ContentPage>)> done) {
    if (q.provider != core::ContentProvider::Hangar || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QStringLiteral("projects")));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("limit"), QString::number(std::min(q.limit, 25)));
    query.addQueryItem(QStringLiteral("offset"), QString::number(q.offset));
    if (!q.text.empty()) query.addQueryItem(QStringLiteral("q"), QString::fromStdString(q.text));
    if (const auto plat = platformParam(q.loader); !plat.isEmpty()) query.addQueryItem(QStringLiteral("platform"), plat);
    if (q.sort == core::ContentSort::Downloads || (q.sort == core::ContentSort::Relevance && q.text.empty())) {
        query.addQueryItem(QStringLiteral("sort"), QStringLiteral("-downloads"));
    } else if (q.sort == core::ContentSort::Updated) {
        query.addQueryItem(QStringLiteral("sort"), QStringLiteral("-updated"));
    }
    url.setQuery(query);
    get(id, url, [done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) done(*err);
        else done(parseHangarSearch(std::get<QByteArray>(result)));
    });
}

void HangarContentSource::versions(const QString& id, const std::string& projectId, const core::ContentQuery& q,
                                   std::function<void(ContentResult<std::vector<core::ContentVersion>>)> done) {
    if (q.provider != core::ContentProvider::Hangar ||
        !core::validContentId(core::ContentProvider::Hangar, projectId) || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    versionPage(id, projectId, q, 0, {}, std::move(done));
}

void HangarContentSource::versionPage(const QString& id, const std::string& projectId,
                                      const core::ContentQuery& q, int offset, Versions versions,
                                      std::function<void(ContentResult<Versions>)> done) {
    auto url = options_.base.resolved(QUrl(QString::fromStdString("projects/" + projectId + "/versions")));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("25"));
    query.addQueryItem(QStringLiteral("offset"), QString::number(offset));
    if (const auto plat = platformParam(q.loader); !plat.isEmpty()) query.addQueryItem(QStringLiteral("platform"), plat);
    url.setQuery(query);
    get(id, url, [this, id, projectId, q, offset, versions = std::move(versions),
                  done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) return done(*err);
        const auto& bytes = std::get<QByteArray>(result);
        auto parsed = parseHangarVersions(bytes, projectId, q.loader, q.gameVersion);
        if (const auto* err = std::get_if<ContentError>(&parsed)) return done(*err);
        for (auto& v : std::get<Versions>(parsed)) versions.push_back(std::move(v));
        const auto root = QJsonDocument::fromJson(bytes).object();
        const auto page = root.value("pagination").toObject();
        const int count = page.value("count").toInt(-1);
        const int received = static_cast<int>(root.value("result").toArray().size());
        if (page.value("offset").toInt(-1) != offset || count < 0 || (received == 0 && offset < count))
            return done(ContentError::InvalidResponse);
        const int next = offset + received;
        if (next >= count) return done(std::move(versions));
        if (next > 10000) return done(ContentError::InvalidResponse);
        versionPage(id, projectId, q, next, std::move(versions), std::move(done));
    });
}

void HangarContentSource::cancel(const QString& id) {
    http_->cancelPrefix(id);
}

} // namespace hustmcl::services
