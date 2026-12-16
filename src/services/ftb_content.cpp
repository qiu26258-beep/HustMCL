#include <hustmcl/services/ftb_content.h>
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
std::string idString(const QJsonValue& v) {
    if (!integer(v, 999999999999.0) || v.toDouble() < 1) return {};
    return QString::number(static_cast<quint64>(v.toDouble())).toStdString();
}
std::string normalizeLoader(const QString& name) {
    const auto lower = name.trimmed().toLower().toStdString();
    if (lower == "forge" || lower == "fabric" || lower == "neoforge" || lower == "quilt") return lower;
    if (lower == "neo-forge") return "neoforge";
    return {};
}
std::string normalizeReleaseType(const QString& type) {
    const auto lower = type.trimmed().toLower();
    if (lower == QLatin1String("release")) return "release";
    if (lower == QLatin1String("beta")) return "beta";
    if (lower == QLatin1String("alpha")) return "alpha";
    return "release";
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
} // namespace

struct FtbContentSource::BatchJob {
    QString opId;
    std::vector<std::string> ids;
    std::vector<std::optional<FtbPackDetail>> results;
    std::size_t nextIndex = 0;
    std::size_t inFlight = 0;
    bool cancelled = false;
    bool settled = false;
    ContentError detailError = ContentError::None;
    std::function<void(ContentResult<std::vector<FtbPackDetail>>)> done;
};

ContentResult<std::vector<std::string>> parseFtbPackIdList(const QByteArray& bytes) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (!root.value(QLatin1String("packs")).isArray()) return ContentError::InvalidResponse;
    std::vector<std::string> ids;
    QSet<QString> seen;
    for (const auto& item : root.value(QLatin1String("packs")).toArray()) {
        const auto id = idString(item);
        if (!core::validContentId(core::ContentProvider::Ftb, id)) continue;
        const auto qid = QString::fromStdString(id);
        if (seen.contains(qid)) continue;
        seen.insert(qid);
        ids.push_back(id);
    }
    return ids;
}

ContentResult<FtbPackDetail> parseFtbPackDetail(const QByteArray& bytes) {
    if (bytes.size() > detail::kMaxMarketBody) return ContentError::InvalidResponse;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return ContentError::InvalidResponse;
    const auto root = doc.object();
    if (root.value(QLatin1String("status")).toString() == QLatin1String("error")) {
        return ContentError::NotFound;
    }
    const auto id = idString(root.value(QLatin1String("id")));
    const auto title = stripControl(root.value(QLatin1String("name")).toString(), 256);
    if (!core::validContentId(core::ContentProvider::Ftb, id) || title.empty()) {
        return ContentError::InvalidResponse;
    }
    auto slug = stripControl(root.value(QLatin1String("slug")).toString(), 128);
    if (slug.empty()) slug = "pack-" + id;
    auto desc = stripControl(root.value(QLatin1String("synopsis")).toString(), 4096);
    if (desc.empty()) desc = stripControl(root.value(QLatin1String("description")).toString(), 500);
    const std::uint64_t installs = integer(root.value(QLatin1String("installs")), 9007199254740991.0)
                                       ? static_cast<std::uint64_t>(root.value(QLatin1String("installs")).toDouble())
                                       : 0;
    const std::string pageUrl = "https://www.feed-the-beast.com/modpacks/" + id + "-" + slug;

    FtbPackDetail detail;
    detail.project.provider = core::ContentProvider::Ftb;
    detail.project.id = id;
    detail.project.slug = slug;
    detail.project.title = title;
    detail.project.description = desc;
    detail.project.downloads = installs;
    detail.project.kind = core::ContentKind::Modpack;
    detail.project.pageUrl = core::validSafeExternalUrl(pageUrl, false) ? pageUrl : std::string{};

    if (root.value(QLatin1String("versions")).isArray()) {
        const auto arr = root.value(QLatin1String("versions")).toArray();
        QSet<QString> seenVersions;
        // FTB returns versions oldest->newest; iterate in reverse so newest is first.
        for (qsizetype i = arr.size() - 1; i >= 0; --i) {
            if (!arr.at(i).isObject()) continue;
            const auto vo = arr.at(i).toObject();
            if (vo.value(QLatin1String("private")).toBool(false)) continue;
            const auto vid = idString(vo.value(QLatin1String("id")));
            const auto vname = stripControl(vo.value(QLatin1String("name")).toString(), 256);
            if (!core::validContentId(core::ContentProvider::Ftb, vid) || vname.empty()) continue;
            const auto qvid = QString::fromStdString(vid);
            if (seenVersions.contains(qvid)) continue;
            seenVersions.insert(qvid);

            core::ContentVersion v;
            v.id = vid;
            v.projectId = id;
            v.name = vname;
            v.number = vname;
            v.releaseType = normalizeReleaseType(vo.value(QLatin1String("type")).toString());
            v.provider = core::ContentProvider::Ftb;
            v.downloadUrl = "https://api.feed-the-beast.com/v1/modpacks/public/modpack/" + id + "/" + vid;
            v.linkKind = core::DownloadLinkKind::ManifestApi;
            v.pageUrl = detail.project.pageUrl;
            if (vo.value(QLatin1String("targets")).isArray()) {
                for (const auto& tval : vo.value(QLatin1String("targets")).toArray()) {
                    if (!tval.isObject()) continue;
                    const auto to = tval.toObject();
                    const auto ttype = to.value(QLatin1String("type")).toString().trimmed().toLower();
                    const auto tname = to.value(QLatin1String("name")).toString().trimmed().toLower();
                    const auto tver = stripControl(to.value(QLatin1String("version")).toString(), 64);
                    if (ttype == QLatin1String("game") && tname == QLatin1String("minecraft") && !tver.empty()) {
                        v.gameVersions.push_back(tver);
                    } else if (ttype == QLatin1String("modloader")) {
                        if (const auto loader = normalizeLoader(tname); !loader.empty()) {
                            v.loaders.push_back(loader);
                        }
                    }
                }
            }
            detail.versions.push_back(std::move(v));
        }
    }

    if (!detail.versions.empty()) {
        const auto& latest = detail.versions.front();
        detail.project.latestVersionId = latest.id;
        core::PopularModpack pop;
        pop.provider = core::ContentProvider::Ftb;
        pop.id = id;
        pop.slug = slug;
        pop.title = title;
        pop.description = desc;
        pop.downloads = installs;
        pop.versionId = latest.id;
        pop.versionName = latest.name;
        pop.gameVersions = latest.gameVersions;
        pop.loaders = latest.loaders;
        pop.downloadUrl = latest.downloadUrl;
        pop.linkKind = core::DownloadLinkKind::ManifestApi;
        pop.pageUrl = detail.project.pageUrl;
        pop.directDownloadSupported = false;
        pop.importSupported = false;
        if (core::validPopularModpack(pop)) detail.popular = std::move(pop);
    }
    return detail;
}

FtbContentSource::FtbContentSource(Options options, QObject* parent)
    : QObject(parent), options_(std::move(options)), http_(std::make_unique<detail::MarketHttpClient>(this)) {}

FtbContentSource::~FtbContentSource() {
    for (const auto& [id, job] : jobs_) {
        Q_UNUSED(id);
        job->cancelled = true;
        job->settled = true;
    }
    jobs_.clear();
    http_.reset();
}

void FtbContentSource::get(const QString& id, const QUrl& url, std::function<void(ContentResult<QByteArray>)> done) {
    if (!detail::allowedMarketBase(options_.base, QUrl(QStringLiteral("https://api.feed-the-beast.com/v1/modpacks/")), options_.allowLoopbackHttp)) {
        done(ContentError::InvalidRequest);
        return;
    }
    http_->get(id, url, options_.timeoutMs, {}, false, std::move(done));
}

void FtbContentSource::fetchDetails(const QString& opId, std::vector<std::string> ids,
                                    std::function<void(ContentResult<std::vector<FtbPackDetail>>)> done) {
    if (ids.empty()) {
        done(std::vector<FtbPackDetail>{});
        return;
    }
    auto job = std::make_shared<BatchJob>();
    job->opId = opId;
    job->ids = std::move(ids);
    job->results.resize(job->ids.size());
    job->done = std::move(done);
    jobs_[opId] = job;

    const QPointer<FtbContentSource> guard(this);
    auto finish = [guard, job](ContentResult<std::vector<FtbPackDetail>> res) {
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
        while (job->inFlight < 4 && job->nextIndex < job->ids.size()) {
            const std::size_t idx = job->nextIndex++;
            ++job->inFlight;
            const auto url = guard->options_.base.resolved(QUrl(QString::fromStdString("public/modpack/" + job->ids[idx])));
            guard->get(job->opId + QStringLiteral("#d") + QString::number(idx), url,
                       [guard, job, idx, finish, pump](ContentResult<QByteArray> res) {
                           if (!guard || job->settled) return;
                           --job->inFlight;
                           if (job->cancelled) {
                               if (job->inFlight == 0) finish(ContentError::Cancelled);
                               return;
                           }
                           if (const auto* bytes = std::get_if<QByteArray>(&res)) {
                               auto parsed = parseFtbPackDetail(*bytes);
                               if (auto* detail = std::get_if<FtbPackDetail>(&parsed)) {
                                   job->results[idx] = std::move(*detail);
                               } else {
                                   job->detailError = std::get<ContentError>(parsed);
                               }
                           } else {
                               job->detailError = std::get<ContentError>(res);
                           }
                           if (job->inFlight == 0 && job->nextIndex >= job->ids.size()) {
                               std::vector<FtbPackDetail> out;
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

void FtbContentSource::search(const QString& id, const core::ContentQuery& q,
                              std::function<void(ContentResult<core::ContentPage>)> done) {
    if (q.provider != core::ContentProvider::Ftb || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    // Request the full supported window so total is independent of the current page.
    constexpr int fetchCount = 50;
    QUrl url;
    if (q.text.empty()) {
        url = options_.base.resolved(QUrl(QStringLiteral("public/modpack/popular/installs/") + QString::number(fetchCount)));
    } else {
        url = options_.base.resolved(QUrl(QStringLiteral("public/modpack/search/") + QString::number(fetchCount)));
        QUrlQuery uq;
        uq.addQueryItem(QStringLiteral("term"), QString::fromStdString(q.text));
        url.setQuery(uq);
    }
    const QPointer<FtbContentSource> guard(this);
    get(id + QStringLiteral("#list"), url, [guard, id, q, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (!guard) return;
        if (const auto* err = std::get_if<ContentError>(&result)) { done(*err); return; }
        auto parsedIds = parseFtbPackIdList(std::get<QByteArray>(result));
        if (const auto* err = std::get_if<ContentError>(&parsedIds)) { done(*err); return; }
        const auto& allIds = std::get<std::vector<std::string>>(parsedIds);
        const int total = static_cast<int>(allIds.size());
        std::vector<std::string> slice;
        if (q.offset < total) {
            const int end = std::min(total, q.offset + q.limit);
            slice.assign(allIds.begin() + q.offset, allIds.begin() + end);
        }
        guard->fetchDetails(id, std::move(slice), [q, total, done = std::move(done)](ContentResult<std::vector<FtbPackDetail>> details) mutable {
            if (const auto* err = std::get_if<ContentError>(&details)) { done(*err); return; }
            core::ContentPage page;
            page.offset = q.offset;
            page.limit = q.limit;
            page.total = total;
            for (auto& d : std::get<std::vector<FtbPackDetail>>(std::move(details))) {
                page.projects.push_back(std::move(d.project));
            }
            done(std::move(page));
        });
    });
}

void FtbContentSource::versions(const QString& id, const std::string& projectId, const core::ContentQuery& q,
                                std::function<void(ContentResult<std::vector<core::ContentVersion>>)> done) {
    if (q.provider != core::ContentProvider::Ftb ||
        !core::validContentId(core::ContentProvider::Ftb, projectId) || !core::validContentQuery(q)) {
        done(ContentError::InvalidRequest);
        return;
    }
    const auto url = options_.base.resolved(QUrl(QString::fromStdString("public/modpack/" + projectId)));
    get(id, url, [done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (const auto* err = std::get_if<ContentError>(&result)) { done(*err); return; }
        auto parsed = parseFtbPackDetail(std::get<QByteArray>(result));
        if (const auto* err = std::get_if<ContentError>(&parsed)) { done(*err); return; }
        done(std::move(std::get<FtbPackDetail>(parsed).versions));
    });
}

void FtbContentSource::fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                                            std::function<void(ContentResult<std::vector<core::PopularModpack>>)> done) {
    if (operationId.isEmpty() || !core::validPopularModpacksQuery(query)) {
        done(ContentError::InvalidRequest);
        return;
    }
    const auto url = options_.base.resolved(QUrl(QStringLiteral("public/modpack/popular/installs/") + QString::number(query.limitPerProvider)));
    const QPointer<FtbContentSource> guard(this);
    get(operationId + QStringLiteral("#list"), url, [guard, operationId, done = std::move(done)](ContentResult<QByteArray> result) mutable {
        if (!guard) return;
        if (const auto* err = std::get_if<ContentError>(&result)) { done(*err); return; }
        auto parsedIds = parseFtbPackIdList(std::get<QByteArray>(result));
        if (const auto* err = std::get_if<ContentError>(&parsedIds)) { done(*err); return; }
        guard->fetchDetails(operationId, std::move(std::get<std::vector<std::string>>(parsedIds)),
                            [done = std::move(done)](ContentResult<std::vector<FtbPackDetail>> details) mutable {
                                if (const auto* err = std::get_if<ContentError>(&details)) { done(*err); return; }
                                std::vector<core::PopularModpack> packs;
                                for (auto& d : std::get<std::vector<FtbPackDetail>>(std::move(details))) {
                                    if (d.popular) packs.push_back(std::move(*d.popular));
                                }
                                done(std::move(packs));
                            });
    });
}

void FtbContentSource::cancel(const QString& id) {
    if (id.isEmpty()) return;
    if (const auto it = jobs_.find(id); it != jobs_.end()) {
        it->second->cancelled = true;
    }
    http_->cancelPrefix(id);
}

} // namespace hustmcl::services
