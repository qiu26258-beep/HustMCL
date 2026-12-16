#include <hustmcl/services/modrinth_content.h>
#include "market_http.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <map>

namespace hustmcl::services {
using namespace application;
namespace {
bool text(const QJsonObject& o, const char* key, int maximum, bool empty = false) {
    return o.value(key).isString() && o.value(key).toString().size() <= maximum && (empty || !o.value(key).toString().isEmpty());
}
std::string s(const QJsonObject& o, const char* key) { return o.value(key).toString().toUtf8().toStdString(); }
bool integer(const QJsonValue& v, double maximum) {
    return v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= 0 &&
           v.toDouble() <= maximum && std::floor(v.toDouble()) == v.toDouble();
}
bool strings(const QJsonValue& value, std::vector<std::string>& result) {
    if (!value.isArray() || value.toArray().size() > 500) return false;
    for (const auto& v : value.toArray()) {
        if (!v.isString() || v.toString().size() > 128) return false;
        result.push_back(v.toString().toUtf8().toStdString());
    }
    return true;
}
QByteArray jsonArray(const std::vector<std::string>& values) {
    QJsonArray arr;
    for (const auto& value : values) arr.append(QString::fromStdString(value));
    return QJsonDocument(arr).toJson(QJsonDocument::Compact);
}
QString projectTypeString(core::ContentKind kind) {
    switch (kind) {
    case core::ContentKind::Mod: return QStringLiteral("mod");
    case core::ContentKind::Modpack: return QStringLiteral("modpack");
    case core::ContentKind::ResourcePack: return QStringLiteral("resourcepack");
    case core::ContentKind::Shader: return QStringLiteral("shader");
    case core::ContentKind::Plugin: return {};
    }
    return {};
}
QString sortIndexString(core::ContentSort sort) {
    switch (sort) {
    case core::ContentSort::Relevance: return QStringLiteral("relevance");
    case core::ContentSort::Downloads: return QStringLiteral("downloads");
    case core::ContentSort::Updated: return QStringLiteral("updated");
    }
    return QStringLiteral("relevance");
}
ContentResult<core::ContentVersion> parseVersionObject(const QJsonObject& o, const std::string& expectedProjectId,
                                                       core::ContentKind kind) {
    core::ContentVersion v;
    const auto projId = s(o, "project_id");
    if (!text(o, "id", 8) || !core::validContentId(s(o, "id")) || !core::validContentId(projId) ||
        (!expectedProjectId.empty() && projId != expectedProjectId) ||
        !text(o, "name", 512) || !text(o, "version_number", 256) || !text(o, "version_type", 16) ||
        !strings(o.value("game_versions"), v.gameVersions) || !strings(o.value("loaders"), v.loaders) ||
        !o.value("files").isArray() || o.value("files").toArray().size() > 100 ||
        !o.value("dependencies").isArray() || o.value("dependencies").toArray().size() > 5000) {
        return ContentError::InvalidResponse;
    }
    v.id = s(o, "id");
    v.projectId = projId;
    v.name = s(o, "name");
    v.number = s(o, "version_number");
    v.releaseType = s(o, "version_type");
    v.provider = core::ContentProvider::Modrinth;
    if (v.releaseType != "release" && v.releaseType != "beta" && v.releaseType != "alpha") {
        return ContentError::InvalidResponse;
    }
    for (const auto& f : o.value("files").toArray()) {
        if (!f.isObject()) return ContentError::InvalidResponse;
        const auto file = f.toObject();
        const double maxFileSize = (kind == core::ContentKind::Modpack ? 1024.0 : 512.0) * 1024 * 1024;
        if (!text(file, "filename", 180) || !text(file, "url", 4096) ||
            !integer(file.value("size"), maxFileSize) ||
            !file.value("primary").isBool() || !file.value("hashes").isObject()) {
            return ContentError::InvalidResponse;
        }
        core::ContentFile contentFile;
        contentFile.name = s(file, "filename");
        contentFile.download = {s(file, "url"), s(file.value("hashes").toObject(), "sha1"),
                                static_cast<std::uint64_t>(file.value("size").toDouble())};
        contentFile.primary = file.value("primary").toBool();
        v.files.push_back(std::move(contentFile));
    }
    for (const auto& d : o.value("dependencies").toArray()) {
        if (!d.isObject()) return ContentError::InvalidResponse;
        const auto dep = d.toObject();
        const auto p = s(dep, "project_id"), id = s(dep, "version_id"), type = s(dep, "dependency_type");
        if ((!p.empty() && !core::validContentId(p)) || (!id.empty() && !core::validContentId(id)) ||
            (type != "required" && type != "optional" && type != "incompatible" && type != "embedded")) {
            return ContentError::InvalidResponse;
        }
        v.dependencies.push_back({p, id, type});
    }
    core::ContentQuery checkQ;
    checkQ.provider = core::ContentProvider::Modrinth;
    checkQ.kind = kind;
    if (const auto selected = core::contentDownloadFile(v, checkQ)) {
        v.downloadUrl = selected->download.url;
        v.linkKind = core::DownloadLinkKind::DirectArchive;
    }
    return v;
}
std::optional<core::PopularModpack> buildPopularModpack(const core::ContentProject& project,
                                                        const core::ContentVersion& version) {
    core::ContentQuery checkQ;
    checkQ.provider = core::ContentProvider::Modrinth;
    checkQ.kind = core::ContentKind::Modpack;
    const auto file = core::contentDownloadFile(version, checkQ);
    if (!file) return std::nullopt;
    core::PopularModpack pack;
    pack.provider = core::ContentProvider::Modrinth;
    pack.id = project.id;
    pack.slug = project.slug;
    pack.title = project.title;
    pack.description = project.description;
    pack.downloads = project.downloads;
    pack.versionId = version.id;
    pack.versionName = !version.number.empty() ? version.number : version.name;
    pack.gameVersions = version.gameVersions;
    pack.loaders = version.loaders;
    pack.downloadUrl = file->download.url;
    pack.linkKind = core::DownloadLinkKind::DirectArchive;
    pack.fileName = file->name;
    pack.sha1 = file->download.sha1;
    pack.fileSize = file->download.size;
    pack.pageUrl = project.pageUrl;
    pack.directDownloadSupported = true;
    pack.importSupported = true;
    if (!core::validPopularModpack(pack)) return std::nullopt;
    return pack;
}
} // namespace

struct ModrinthContentSource::PopularJob {
    QString opId;
    core::PopularModpacksQuery query;
    std::vector<core::ContentProject> projects;
    std::vector<std::optional<core::PopularModpack>> resolved;
    std::size_t nextIndex = 0;
    std::size_t inFlight = 0;
    bool cancelled = false;
    bool settled = false;
    ContentError detailError = ContentError::None;
    std::function<void(ContentResult<std::vector<core::PopularModpack>>)> done;
};

ContentResult<core::ContentPage> parseModrinthSearch(const QByteArray& bytes, core::ContentKind expectedKind) {
    const auto expectedType = projectTypeString(expectedKind);
    if (expectedType.isEmpty() || bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (!root.value("hits").isArray() || root.value("hits").toArray().size() > 100 ||
        !integer(root.value("offset"), 10000) || !integer(root.value("limit"), 100) || root.value("limit").toInt() < 1 ||
        !integer(root.value("total_hits"), 2147483647)) {
        return ContentError::InvalidResponse;
    }
    core::ContentPage page;
    page.offset = root.value("offset").toInt();
    page.limit = root.value("limit").toInt();
    page.total = root.value("total_hits").toInt();
    QSet<QString> ids;
    for (const auto& value : root.value("hits").toArray()) {
        if (!value.isObject()) return ContentError::InvalidResponse;
        const auto o = value.toObject();
        if (!text(o, "project_id", 8) || !core::validContentId(s(o, "project_id")) || !text(o, "slug", 128) ||
            !text(o, "title", 256) || !text(o, "description", 4096, true) ||
            !integer(o.value("downloads"), 9007199254740991.0) ||
            o.value("project_type").toString() != expectedType || ids.contains(o.value("project_id").toString())) {
            return ContentError::InvalidResponse;
        }
        ids.insert(o.value("project_id").toString());
        core::ContentProject project;
        project.provider = core::ContentProvider::Modrinth;
        project.id = s(o, "project_id");
        project.slug = s(o, "slug");
        project.title = s(o, "title");
        project.description = s(o, "description");
        project.downloads = static_cast<std::uint64_t>(o.value("downloads").toDouble());
        project.kind = expectedKind;
        project.pageUrl = "https://modrinth.com/" + expectedType.toStdString() + "/" + project.slug;
        const auto latest = s(o, "latest_version");
        if (core::validContentId(latest)) project.latestVersionId = latest;
        page.projects.push_back(std::move(project));
    }
    if (static_cast<int>(page.projects.size()) > page.limit) return ContentError::InvalidResponse;
    return page;
}

ContentResult<std::vector<core::ContentVersion>> parseModrinthVersions(const QByteArray& bytes,
                                                                       const std::string& projectId,
                                                                       core::ContentKind kind) {
    if (bytes.size() > detail::kMaxMarketBody || !core::validContentId(projectId)) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isArray() || doc.array().size() > 2000) return ContentError::InvalidResponse;
    std::vector<core::ContentVersion> versions;
    QSet<QString> ids;
    for (const auto& value : doc.array()) {
        if (!value.isObject()) return ContentError::InvalidResponse;
        auto parsed = parseVersionObject(value.toObject(), projectId, kind);
        if (const auto* err = std::get_if<ContentError>(&parsed)) return *err;
        auto version = std::get<core::ContentVersion>(std::move(parsed));
        const auto id = QString::fromStdString(version.id);
        if (ids.contains(id)) return ContentError::InvalidResponse;
        ids.insert(id);
        versions.push_back(std::move(version));
    }
    return versions;
}

ContentResult<std::vector<core::ContentVersion>> parseModrinthBatchVersions(const QByteArray& bytes,
                                                                            core::ContentKind kind) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isArray() || doc.array().size() > 100) return ContentError::InvalidResponse;
    std::vector<core::ContentVersion> versions;
    QSet<QString> ids;
    for (const auto& value : doc.array()) {
        if (!value.isObject()) return ContentError::InvalidResponse;
        auto parsed = parseVersionObject(value.toObject(), {}, kind);
        if (const auto* err = std::get_if<ContentError>(&parsed)) return *err;
        auto version = std::get<core::ContentVersion>(std::move(parsed));
        const auto id = QString::fromStdString(version.id);
        if (ids.contains(id)) return ContentError::InvalidResponse;
        ids.insert(id);
        versions.push_back(std::move(version));
    }
    return versions;
}

ModrinthContentSource::ModrinthContentSource(Options options, QObject* parent)
    : QObject(parent), options_(std::move(options)), http_(std::make_unique<detail::MarketHttpClient>(this)) {}

ModrinthContentSource::~ModrinthContentSource() {
    for (const auto& [id, job] : popularJobs_) {
        Q_UNUSED(id);
        job->cancelled = true;
        job->settled = true;
    }
    popularJobs_.clear();
    http_.reset();
}

void ModrinthContentSource::get(const QString& id, const QUrl& url, std::function<void(ContentResult<QByteArray>)> done) {
    if (!detail::allowedMarketBase(options_.base, QUrl(QStringLiteral("https://api.modrinth.com/v2/")), options_.allowLoopbackHttp)) {
        done(ContentError::InvalidRequest);
        return;
    }
    http_->get(id, url, options_.timeoutMs, {}, false, std::move(done));
}

void ModrinthContentSource::search(const QString& id, const core::ContentQuery& q,
                                   std::function<void(ContentResult<core::ContentPage>)> done) {
    if (q.provider != core::ContentProvider::Modrinth || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    const auto type = projectTypeString(q.kind);
    auto url = options_.base.resolved(QUrl(QStringLiteral("search")));
    QJsonArray facets{QJsonArray{QStringLiteral("project_type:") + type}};
    if (!q.loader.empty()) facets.append(QJsonArray{QString::fromStdString("categories:" + q.loader)});
    if (!q.gameVersion.empty()) facets.append(QJsonArray{QString::fromStdString("versions:" + q.gameVersion)});
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("query"), QString::fromStdString(q.text));
    query.addQueryItem(QStringLiteral("limit"), QString::number(q.limit));
    query.addQueryItem(QStringLiteral("offset"), QString::number(q.offset));
    query.addQueryItem(QStringLiteral("index"), sortIndexString(q.sort));
    query.addQueryItem(QStringLiteral("facets"), QString::fromUtf8(QJsonDocument(facets).toJson(QJsonDocument::Compact)));
    url.setQuery(query);
    get(id, url, [q, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* e = std::get_if<ContentError>(&result)) { done(*e); return; }
        auto page = parseModrinthSearch(std::get<QByteArray>(result), q.kind);
        if (const auto* p = std::get_if<core::ContentPage>(&page); p && (p->offset != q.offset || p->limit != q.limit)) {
            done(ContentError::InvalidResponse);
            return;
        }
        done(std::move(page));
    });
}

void ModrinthContentSource::versions(const QString& id, const std::string& projectId, const core::ContentQuery& q,
                                     std::function<void(ContentResult<std::vector<core::ContentVersion>>)> done) {
    if (q.provider != core::ContentProvider::Modrinth || !core::validContentId(projectId) || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QString::fromStdString("project/" + projectId + "/version")));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("include_changelog"), QStringLiteral("false"));
    if (!q.loader.empty()) query.addQueryItem(QStringLiteral("loaders"), QString::fromUtf8(jsonArray({q.loader})));
    if (!q.gameVersion.empty()) query.addQueryItem(QStringLiteral("game_versions"), QString::fromUtf8(jsonArray({q.gameVersion})));
    url.setQuery(query);
    const auto kind = q.kind;
    get(id, url, [projectId, kind, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* e = std::get_if<ContentError>(&result)) done(*e);
        else done(parseModrinthVersions(std::get<QByteArray>(result), projectId, kind));
    });
}

void ModrinthContentSource::fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                                                 std::function<void(ContentResult<std::vector<core::PopularModpack>>)> done) {
    if (operationId.isEmpty() || !core::validPopularModpacksQuery(query) || popularJobs_.contains(operationId)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto job = std::make_shared<PopularJob>();
    job->opId = operationId;
    job->query = query;
    job->done = std::move(done);
    popularJobs_[operationId] = job;

    core::ContentQuery searchQ;
    searchQ.provider = core::ContentProvider::Modrinth;
    searchQ.kind = core::ContentKind::Modpack;
    searchQ.sort = core::ContentSort::Downloads;
    searchQ.gameVersion = query.gameVersion;
    searchQ.loader = query.loader;
    searchQ.offset = 0;
    searchQ.limit = query.limitPerProvider;

    const QPointer<ModrinthContentSource> guard(this);
    auto finishJob = [guard, job](ContentResult<std::vector<core::PopularModpack>> result) {
        if (!guard || job->settled) return;
        job->settled = true;
        guard->popularJobs_.erase(job->opId);
        job->done(std::move(result));
    };

    search(operationId + QStringLiteral("#search"), searchQ, [guard, job, finishJob](ContentResult<core::ContentPage> result) mutable {
        if (!guard || job->settled) return;
        if (job->cancelled) { finishJob(ContentError::Cancelled); return; }
        if (const auto* err = std::get_if<ContentError>(&result)) { finishJob(*err); return; }
        auto page = std::get<core::ContentPage>(std::move(result));
        if (page.projects.empty()) { finishJob(std::vector<core::PopularModpack>{}); return; }
        job->projects = std::move(page.projects);

        // Unfiltered query: resolve all latest_version IDs in one batch HTTP call!
        const bool unfiltered = job->query.gameVersion.empty() && job->query.loader.empty();
        std::vector<std::string> versionIds;
        if (unfiltered) {
            for (const auto& project : job->projects) {
                if (!project.latestVersionId.empty()) versionIds.push_back(project.latestVersionId);
            }
        }
        if (unfiltered && !versionIds.empty()) {
            auto url = guard->options_.base.resolved(QUrl(QStringLiteral("versions")));
            QUrlQuery uq;
            uq.addQueryItem(QStringLiteral("ids"), QString::fromUtf8(jsonArray(versionIds)));
            url.setQuery(uq);
            guard->get(job->opId + QStringLiteral("#batch"), url, [guard, job, finishJob](ContentResult<QByteArray> batchBytes) mutable {
                if (!guard || job->settled) return;
                if (job->cancelled) { finishJob(ContentError::Cancelled); return; }
                if (const auto* err = std::get_if<ContentError>(&batchBytes)) { finishJob(*err); return; }
                auto parsed = parseModrinthBatchVersions(std::get<QByteArray>(batchBytes), core::ContentKind::Modpack);
                if (const auto* err = std::get_if<ContentError>(&parsed)) { finishJob(*err); return; }
                std::map<std::string, core::ContentVersion> byProject;
                for (auto& v : std::get<std::vector<core::ContentVersion>>(std::move(parsed))) {
                    byProject.emplace(v.projectId, std::move(v));
                }
                std::vector<core::PopularModpack> packs;
                for (const auto& project : job->projects) {
                    const auto it = byProject.find(project.id);
                    if (it == byProject.end()) continue;
                    if (auto pack = buildPopularModpack(project, it->second)) packs.push_back(std::move(*pack));
                }
                finishJob(std::move(packs));
            });
            return;
        }

        // Filtered query: fetch matching versions per project with bounded concurrency (4)
        job->resolved.resize(job->projects.size());
        auto pump = std::make_shared<std::function<void()>>();
        *pump = [guard, job, finishJob, weak = std::weak_ptr(pump)]() {
            const auto pump = weak.lock();
            if (!pump) return;
            if (!guard || job->settled) return;
            if (job->cancelled) {
                if (job->inFlight == 0) finishJob(ContentError::Cancelled);
                return;
            }
            while (job->inFlight < 4 && job->nextIndex < job->projects.size()) {
                const std::size_t idx = job->nextIndex++;
                ++job->inFlight;
                core::ContentQuery vq;
                vq.provider = core::ContentProvider::Modrinth;
                vq.kind = core::ContentKind::Modpack;
                vq.gameVersion = job->query.gameVersion;
                vq.loader = job->query.loader;
                guard->versions(job->opId + QStringLiteral("#v") + QString::number(idx), job->projects[idx].id, vq,
                                [guard, job, idx, finishJob, pump](ContentResult<std::vector<core::ContentVersion>> vres) {
                                    if (!guard || job->settled) return;
                                    --job->inFlight;
                                    if (job->cancelled) {
                                        if (job->inFlight == 0) finishJob(ContentError::Cancelled);
                                        return;
                                    }
                                    if (const auto* err = std::get_if<ContentError>(&vres)) job->detailError = *err;
                                    if (const auto* list = std::get_if<std::vector<core::ContentVersion>>(&vres)) {
                                        for (const auto& v : *list) {
                                            if (auto pack = buildPopularModpack(job->projects[idx], v)) {
                                                job->resolved[idx] = std::move(*pack);
                                                break;
                                            }
                                        }
                                    }
                                    if (job->inFlight == 0 && job->nextIndex >= job->projects.size()) {
                                        std::vector<core::PopularModpack> packs;
                                        for (auto& item : job->resolved) {
                                            if (item) packs.push_back(std::move(*item));
                                        }
                                        if (packs.empty() && job->detailError != ContentError::None) finishJob(job->detailError);
                                        else finishJob(std::move(packs));
                                    } else {
                                        (*pump)();
                                    }
                                });
            }
        };
        (*pump)();
    });
}

void ModrinthContentSource::cancel(const QString& id) {
    if (id.isEmpty()) return;
    if (const auto it = popularJobs_.find(id); it != popularJobs_.end()) {
        it->second->cancelled = true;
    }
    http_->cancelPrefix(id);
}

} // namespace hustmcl::services
