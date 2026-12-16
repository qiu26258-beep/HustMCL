#include <hustmcl/services/technic_content.h>
#include "market_http.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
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
std::string stripControl(const QString& input, int maxLen) {
    QString out;
    out.reserve(std::min<qsizetype>(input.size(), maxLen));
    for (const QChar c : input.trimmed()) {
        if (out.size() >= maxLen) break;
        if (c == QLatin1Char('\r') || c == QLatin1Char('\n') || c == QLatin1Char('\t')) {
            out.append(QLatin1Char(' '));
        } else if (c.unicode() >= 32 && c.unicode() != 127) {
            out.append(c);
        }
    }
    return out.simplified().toUtf8().toStdString();
}
std::string sanitizeVersionId(const std::string& raw) {
    std::string out;
    for (char c : raw) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.') {
            if (out.size() < 64) out.push_back(c);
        }
    }
    while (!out.empty() && out.front() == '.') out.erase(out.begin());
    while (!out.empty() && out.back() == '.') out.pop_back();
    if (out.empty() || !core::validContentId(core::ContentProvider::Technic, out)) return "latest";
    return out;
}
} // namespace

struct TechnicContentSource::BatchJob {
    QString opId;
    std::vector<TechnicListEntry> entries;
    std::vector<std::optional<TechnicPackDetail>> results;
    std::size_t nextIndex = 0;
    std::size_t inFlight = 0;
    bool cancelled = false;
    bool settled = false;
    ContentError detailError = ContentError::None;
    std::function<void(ContentResult<std::vector<TechnicPackDetail>>)> done;
};

ContentResult<std::vector<TechnicListEntry>> parseTechnicPackList(const QByteArray& bytes) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (!root.value(QLatin1String("modpacks")).isArray()) return ContentError::InvalidResponse;
    std::vector<TechnicListEntry> entries;
    QSet<QString> seen;
    for (const auto& item : root.value(QLatin1String("modpacks")).toArray()) {
        if (!item.isObject()) continue;
        const auto obj = item.toObject();
        const auto slug = obj.value(QLatin1String("slug")).toString().trimmed().toUtf8().toStdString();
        const auto name = stripControl(obj.value(QLatin1String("name")).toString(), 256);
        const auto url = obj.value(QLatin1String("url")).toString().trimmed().toUtf8().toStdString();
        if (!core::validContentId(core::ContentProvider::Technic, slug) || name.empty()) continue;
        const auto qslug = QString::fromStdString(slug);
        if (seen.contains(qslug)) continue;
        seen.insert(qslug);
        entries.push_back({slug, name, core::validSafeExternalUrl(url, false) ? url : std::string{}});
    }
    return entries;
}

ContentResult<TechnicPackDetail> parseTechnicPackDetail(const QByteArray& bytes, const std::string& fallbackSlug) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (root.contains(QLatin1String("error"))) return ContentError::NotFound;

    auto slug = root.value(QLatin1String("name")).toString().trimmed().toUtf8().toStdString();
    if (slug.empty()) slug = fallbackSlug;
    auto title = stripControl(root.value(QLatin1String("displayName")).toString(), 256);
    if (title.empty()) title = slug;
    if (!core::validContentId(core::ContentProvider::Technic, slug) || title.empty()) {
        return ContentError::InvalidResponse;
    }

    const auto desc = stripControl(root.value(QLatin1String("description")).toString(), 4096);
    const auto minecraft = stripControl(root.value(QLatin1String("minecraft")).toString(), 64);
    auto versionStr = stripControl(root.value(QLatin1String("version")).toString(), 128);
    if (versionStr.empty()) versionStr = "latest";
    const std::uint64_t installs = integer(root.value(QLatin1String("installs")), 9007199254740991.0)
                                       ? static_cast<std::uint64_t>(root.value(QLatin1String("installs")).toDouble())
                                       : (integer(root.value(QLatin1String("runs")), 9007199254740991.0)
                                              ? static_cast<std::uint64_t>(root.value(QLatin1String("runs")).toDouble())
                                              : 0);

    auto platformUrl = root.value(QLatin1String("platformUrl")).toString().trimmed().toUtf8().toStdString();
    if (!core::validSafeExternalUrl(platformUrl, false)) {
        platformUrl = "https://www.technicpack.net/modpack/" + slug;
    }

    const auto directUrl = root.value(QLatin1String("url")).toString().trimmed().toUtf8().toStdString();
    const auto solderBase = root.value(QLatin1String("solder")).toString().trimmed().toUtf8().toStdString();

    std::string downloadUrl;
    core::DownloadLinkKind linkKind = core::DownloadLinkKind::ProjectPage;
    if (core::validSafeExternalUrl(directUrl, true)) {
        downloadUrl = directUrl;
        linkKind = core::DownloadLinkKind::DirectArchive;
    } else if (!solderBase.empty()) {
        std::string solderUrl = solderBase;
        if (solderUrl.back() != '/') solderUrl.push_back('/');
        solderUrl += "modpack/" + slug;
        if (core::validSafeExternalUrl(solderUrl, true)) {
            downloadUrl = solderUrl;
            linkKind = core::DownloadLinkKind::ManifestApi;
        }
    }
    if (downloadUrl.empty()) {
        downloadUrl = platformUrl;
        linkKind = core::DownloadLinkKind::ProjectPage;
    }

    TechnicPackDetail detail;
    detail.project.provider = core::ContentProvider::Technic;
    detail.project.id = slug;
    detail.project.slug = slug;
    detail.project.title = title;
    detail.project.description = desc;
    detail.project.downloads = installs;
    detail.project.kind = core::ContentKind::Modpack;
    detail.project.pageUrl = platformUrl;

    const auto versionId = sanitizeVersionId(versionStr);
    detail.project.latestVersionId = versionId;

    core::ContentVersion v;
    v.id = versionId;
    v.projectId = slug;
    v.name = versionStr;
    v.number = versionStr;
    v.releaseType = "release";
    if (!minecraft.empty()) v.gameVersions.push_back(minecraft);
    v.provider = core::ContentProvider::Technic;
    v.downloadUrl = downloadUrl;
    v.linkKind = linkKind;
    v.pageUrl = platformUrl;
    detail.versions.push_back(v);

    core::PopularModpack pop;
    pop.provider = core::ContentProvider::Technic;
    pop.id = slug;
    pop.slug = slug;
    pop.title = title;
    pop.description = desc;
    pop.downloads = installs;
    pop.versionId = versionId;
    pop.versionName = versionStr;
    pop.gameVersions = v.gameVersions;
    pop.downloadUrl = downloadUrl;
    pop.linkKind = linkKind;
    pop.pageUrl = platformUrl;
    pop.directDownloadSupported = false;
    pop.importSupported = false;
    if (core::validPopularModpack(pop)) detail.popular = std::move(pop);

    return detail;
}

TechnicContentSource::TechnicContentSource(Options options, QObject* parent)
    : QObject(parent), options_(std::move(options)), http_(std::make_unique<detail::MarketHttpClient>(this)) {}

TechnicContentSource::~TechnicContentSource() {
    for (const auto& [id, job] : jobs_) {
        Q_UNUSED(id);
        job->cancelled = true;
        job->settled = true;
    }
    jobs_.clear();
    http_.reset();
}

void TechnicContentSource::get(const QString& id, const QUrl& url, std::function<void(ContentResult<QByteArray>)> done) {
    if (!detail::allowedMarketBase(options_.base, QUrl(QStringLiteral("https://api.technicpack.net/")), options_.allowLoopbackHttp)) {
        done(ContentError::InvalidRequest);
        return;
    }
    http_->get(id, url, options_.timeoutMs, {}, false, std::move(done));
}

void TechnicContentSource::fetchDetails(const QString& opId, std::vector<TechnicListEntry> entries,
                                        std::function<void(ContentResult<std::vector<TechnicPackDetail>>)> done) {
    if (entries.empty()) {
        done(std::vector<TechnicPackDetail>{});
        return;
    }
    auto job = std::make_shared<BatchJob>();
    job->opId = opId;
    job->entries = std::move(entries);
    job->results.resize(job->entries.size());
    job->done = std::move(done);
    jobs_[opId] = job;

    const QPointer<TechnicContentSource> guard(this);
    auto finish = [guard, job](ContentResult<std::vector<TechnicPackDetail>> res) {
        if (!guard || job->settled) return;
        job->settled = true;
        guard->jobs_.erase(job->opId);
        job->done(std::move(res));
    };

    auto pump = std::make_shared<std::function<void()>>();
    *pump = [guard, job, finish, weak = std::weak_ptr(pump)]() {
        const auto pump = weak.lock();
        if (!pump) return;
        if (!guard || job->settled) return;
        if (job->cancelled) {
            if (job->inFlight == 0) finish(ContentError::Cancelled);
            return;
        }
        while (job->inFlight < 4 && job->nextIndex < job->entries.size()) {
            const std::size_t idx = job->nextIndex++;
            ++job->inFlight;
            const auto slug = job->entries[idx].slug;
            auto url = guard->options_.base.resolved(QUrl(QString::fromStdString("modpack/" + slug)));
            QUrlQuery uq;
            uq.addQueryItem(QStringLiteral("build"), QStringLiteral("multimc"));
            url.setQuery(uq);
            guard->get(job->opId + QStringLiteral("#d") + QString::number(idx), url,
                       [guard, job, idx, slug, finish, pump](ContentResult<QByteArray> res) {
                           if (!guard || job->settled) return;
                           --job->inFlight;
                           if (job->cancelled) {
                               if (job->inFlight == 0) finish(ContentError::Cancelled);
                               return;
                           }
                           if (const auto* bytes = std::get_if<QByteArray>(&res)) {
                               auto parsed = parseTechnicPackDetail(*bytes, slug);
                               if (auto* detail = std::get_if<TechnicPackDetail>(&parsed)) {
                                   job->results[idx] = std::move(*detail);
                               } else {
                                   job->detailError = std::get<ContentError>(parsed);
                               }
                           } else {
                               job->detailError = std::get<ContentError>(res);
                           }
                           if (job->inFlight == 0 && job->nextIndex >= job->entries.size()) {
                               std::vector<TechnicPackDetail> out;
                               for (auto& item : job->results) {
                                   if (item) out.push_back(std::move(*item));
                               }
                               if (out.empty() && job->detailError != ContentError::None) finish(job->detailError);
                               else finish(std::move(out));
                           } else {
                               (*pump)();
                           }
                       });
        }
    };
    (*pump)();
}

void TechnicContentSource::search(const QString& id, const core::ContentQuery& q,
                                  std::function<void(ContentResult<core::ContentPage>)> done) {
    if (q.provider != core::ContentProvider::Technic || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    QUrl url;
    QUrlQuery uq;
    uq.addQueryItem(QStringLiteral("build"), QStringLiteral("multimc"));
    if (q.text.empty()) {
        url = options_.base.resolved(QUrl(QStringLiteral("trending")));
    } else {
        url = options_.base.resolved(QUrl(QStringLiteral("search")));
        uq.addQueryItem(QStringLiteral("q"), QString::fromStdString(q.text));
    }
    url.setQuery(uq);

    const QPointer<TechnicContentSource> guard(this);
    get(id + QStringLiteral("#list"), url, [guard, id, q, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (!guard) return;
        if (const auto* err = std::get_if<ContentError>(&result)) { done(*err); return; }
        auto parsed = parseTechnicPackList(std::get<QByteArray>(result));
        if (const auto* err = std::get_if<ContentError>(&parsed)) { done(*err); return; }
        const auto& allEntries = std::get<std::vector<TechnicListEntry>>(parsed);
        const int total = static_cast<int>(allEntries.size());
        std::vector<TechnicListEntry> slice;
        if (q.offset < total) {
            const int end = std::min(total, q.offset + q.limit);
            slice.assign(allEntries.begin() + q.offset, allEntries.begin() + end);
        }
        guard->fetchDetails(id, std::move(slice), [q, total, done = std::move(done)](ContentResult<std::vector<TechnicPackDetail>> details) mutable {
            if (const auto* err = std::get_if<ContentError>(&details)) { done(*err); return; }
            core::ContentPage page;
            page.offset = q.offset;
            page.limit = q.limit;
            page.total = total;
            for (auto& d : std::get<std::vector<TechnicPackDetail>>(std::move(details))) {
                page.projects.push_back(std::move(d.project));
            }
            done(std::move(page));
        });
    });
}

void TechnicContentSource::versions(const QString& id, const std::string& projectId, const core::ContentQuery& q,
                                    std::function<void(ContentResult<std::vector<core::ContentVersion>>)> done) {
    if (q.provider != core::ContentProvider::Technic ||
        !core::validContentId(core::ContentProvider::Technic, projectId) || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QString::fromStdString("modpack/" + projectId)));
    QUrlQuery uq;
    uq.addQueryItem(QStringLiteral("build"), QStringLiteral("multimc"));
    url.setQuery(uq);
    get(id, url, [projectId, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) { done(*err); return; }
        auto parsed = parseTechnicPackDetail(std::get<QByteArray>(result), projectId);
        if (const auto* err = std::get_if<ContentError>(&parsed)) { done(*err); return; }
        done(std::move(std::get<TechnicPackDetail>(parsed).versions));
    });
}

void TechnicContentSource::fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                                                std::function<void(ContentResult<std::vector<core::PopularModpack>>)> done) {
    if (operationId.isEmpty() || !core::validPopularModpacksQuery(query)) {
        done(ContentError::InvalidRequest);
        return;
    }
    auto url = options_.base.resolved(QUrl(QStringLiteral("trending")));
    QUrlQuery uq;
    uq.addQueryItem(QStringLiteral("build"), QStringLiteral("multimc"));
    url.setQuery(uq);
    const QPointer<TechnicContentSource> guard(this);
    get(operationId + QStringLiteral("#list"), url,
        [guard, operationId, limit = query.limitPerProvider, done = std::move(done)](ContentResult<QByteArray> result) mutable {
            if (!guard) return;
            if (const auto* err = std::get_if<ContentError>(&result)) { done(*err); return; }
            auto parsed = parseTechnicPackList(std::get<QByteArray>(result));
            if (const auto* err = std::get_if<ContentError>(&parsed)) { done(*err); return; }
            auto entries = std::get<std::vector<TechnicListEntry>>(std::move(parsed));
            if (static_cast<int>(entries.size()) > limit) entries.resize(static_cast<std::size_t>(limit));
            guard->fetchDetails(operationId, std::move(entries),
                                [done = std::move(done)](ContentResult<std::vector<TechnicPackDetail>> details) mutable {
                                    if (const auto* err = std::get_if<ContentError>(&details)) { done(*err); return; }
                                    std::vector<core::PopularModpack> packs;
                                    for (auto& d : std::get<std::vector<TechnicPackDetail>>(std::move(details))) {
                                        if (d.popular) packs.push_back(std::move(*d.popular));
                                    }
                                    done(std::move(packs));
                                });
        });
}

void TechnicContentSource::cancel(const QString& id) {
    if (id.isEmpty()) return;
    if (const auto it = jobs_.find(id); it != jobs_.end()) {
        it->second->cancelled = true;
    }
    http_->cancelPrefix(id);
}

} // namespace hustmcl::services
