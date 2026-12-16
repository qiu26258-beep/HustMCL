#include <hustmcl/services/multi_market_content.h>
#include <hustmcl/services/curseforge_content.h>
#include <hustmcl/services/ftb_content.h>
#include <hustmcl/services/hangar_content.h>
#include <hustmcl/services/modrinth_content.h>
#include <hustmcl/services/technic_content.h>
#include <QPointer>
#include <vector>

namespace hustmcl::services {
using namespace application;

MultiMarketContentSource::MultiMarketContentSource(Providers providers, QObject* parent)
    : QObject(parent), providers_(providers) {}

MultiMarketContentSource::~MultiMarketContentSource() {
    const auto active = active_;
    active_.clear();
    for (const auto& [opId, provider] : active) {
        if (auto* src = sourceFor(provider)) src->cancel(opId);
    }
}

ContentSource* MultiMarketContentSource::sourceFor(core::ContentProvider provider) const {
    switch (provider) {
    case core::ContentProvider::Modrinth: return providers_.modrinth;
    case core::ContentProvider::CurseForge: return providers_.curseForge;
    case core::ContentProvider::Hangar: return providers_.hangar;
    case core::ContentProvider::Ftb: return providers_.ftb;
    case core::ContentProvider::Technic: return providers_.technic;
    }
    return nullptr;
}

void MultiMarketContentSource::search(const QString& operationId, const core::ContentQuery& query,
                                      std::function<void(ContentResult<core::ContentPage>)> done) {
    auto* src = sourceFor(query.provider);
    if (!src || operationId.isEmpty()) {
        done(ContentError::InvalidRequest);
        return;
    }
    active_[operationId] = query.provider;
    const QPointer<MultiMarketContentSource> guard(this);
    src->search(operationId, query, [guard, operationId, done = std::move(done)](ContentResult<core::ContentPage> res) mutable {
        if (guard) guard->active_.erase(operationId);
        done(std::move(res));
    });
}

void MultiMarketContentSource::versions(const QString& operationId, const std::string& projectId,
                                        const core::ContentQuery& query,
                                        std::function<void(ContentResult<std::vector<core::ContentVersion>>)> done) {
    auto* src = sourceFor(query.provider);
    if (!src || operationId.isEmpty()) {
        done(ContentError::InvalidRequest);
        return;
    }
    active_[operationId] = query.provider;
    const QPointer<MultiMarketContentSource> guard(this);
    src->versions(operationId, projectId, query,
                  [guard, operationId, done = std::move(done)](ContentResult<std::vector<core::ContentVersion>> res) mutable {
                      if (guard) guard->active_.erase(operationId);
                      done(std::move(res));
                  });
}

void MultiMarketContentSource::cancel(const QString& operationId) {
    if (const auto it = active_.find(operationId); it != active_.end()) {
        const auto provider = it->second;
        active_.erase(it);
        if (auto* src = sourceFor(provider)) src->cancel(operationId);
    }
}

struct AggregatedPopularModpacksSource::AggregateJob {
    QString opId;
    std::vector<core::ContentProvider> targets;
    std::vector<ProviderFetchStatus> statuses;
    std::vector<std::vector<core::PopularModpack>> perProvider;
    std::size_t pending = 0;
    bool cancelled = false;
    bool settled = false;
    std::function<void(ContentResult<PopularModpacksBatch>)> done;
};

AggregatedPopularModpacksSource::AggregatedPopularModpacksSource(Providers providers, QObject* parent)
    : QObject(parent), providers_(providers) {}

AggregatedPopularModpacksSource::~AggregatedPopularModpacksSource() {
    const auto jobs = jobs_;
    jobs_.clear();
    for (const auto& [opId, job] : jobs) {
        job->cancelled = true;
        job->settled = true;
        for (const auto provider : job->targets) {
            const auto childId = opId + QStringLiteral("#") + QString::fromStdString(core::contentProviderKey(provider));
            if (provider == core::ContentProvider::Modrinth && providers_.modrinth) providers_.modrinth->cancel(childId);
            if (provider == core::ContentProvider::Ftb && providers_.ftb) providers_.ftb->cancel(childId);
            if (provider == core::ContentProvider::Technic && providers_.technic) providers_.technic->cancel(childId);
            if (provider == core::ContentProvider::CurseForge && providers_.curseForge) providers_.curseForge->cancel(childId);
        }
    }
}

void AggregatedPopularModpacksSource::fetch(const QString& operationId, const core::PopularModpacksQuery& query,
                                            std::function<void(ContentResult<PopularModpacksBatch>)> done) {
    if (operationId.isEmpty() || !core::validPopularModpacksQuery(query) || jobs_.contains(operationId)) {
        done(ContentError::InvalidRequest);
        return;
    }

    std::vector<core::ContentProvider> targets;
    if (query.provider.has_value()) {
        targets.push_back(*query.provider);
    } else {
        if (providers_.modrinth) targets.push_back(core::ContentProvider::Modrinth);
        if (providers_.ftb) targets.push_back(core::ContentProvider::Ftb);
        if (providers_.technic) targets.push_back(core::ContentProvider::Technic);
        if (providers_.curseForge) targets.push_back(core::ContentProvider::CurseForge);
    }
    if (targets.empty()) {
        done(ContentError::InvalidRequest);
        return;
    }

    auto job = std::make_shared<AggregateJob>();
    job->opId = operationId;
    job->targets = targets;
    job->statuses.resize(targets.size());
    job->perProvider.resize(targets.size());
    job->pending = targets.size();
    job->done = std::move(done);
    jobs_[operationId] = job;

    const QPointer<AggregatedPopularModpacksSource> guard(this);
    auto onChildDone = [guard, job](std::size_t index, core::ContentProvider provider,
                                    ContentResult<std::vector<core::PopularModpack>> result) {
        if (!guard || job->settled) return;
        if (const auto* err = std::get_if<ContentError>(&result)) {
            job->statuses[index] = {provider, *err, 0};
        } else {
            auto packs = std::get<std::vector<core::PopularModpack>>(std::move(result));
            job->statuses[index] = {provider, ContentError::None, static_cast<int>(packs.size())};
            job->perProvider[index] = std::move(packs);
        }
        if (--job->pending > 0) return;

        job->settled = true;
        guard->jobs_.erase(job->opId);
        if (job->cancelled) {
            job->done(ContentError::Cancelled);
            return;
        }
        PopularModpacksBatch batch;
        batch.statuses = std::move(job->statuses);
        for (auto& group : job->perProvider) {
            for (auto& pack : group) batch.packs.push_back(std::move(pack));
        }
        job->done(std::move(batch));
    };

    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto provider = targets[i];
        const auto childId = operationId + QStringLiteral("#") + QString::fromStdString(core::contentProviderKey(provider));
        auto cb = [onChildDone, i, provider](ContentResult<std::vector<core::PopularModpack>> res) {
            onChildDone(i, provider, std::move(res));
        };
        switch (provider) {
        case core::ContentProvider::Modrinth:
            if (providers_.modrinth) providers_.modrinth->fetchPopularModpacks(childId, query, std::move(cb));
            else cb(ContentError::InvalidRequest);
            break;
        case core::ContentProvider::Ftb:
            if (providers_.ftb) providers_.ftb->fetchPopularModpacks(childId, query, std::move(cb));
            else cb(ContentError::InvalidRequest);
            break;
        case core::ContentProvider::Technic:
            if (providers_.technic) providers_.technic->fetchPopularModpacks(childId, query, std::move(cb));
            else cb(ContentError::InvalidRequest);
            break;
        case core::ContentProvider::CurseForge:
            if (providers_.curseForge) providers_.curseForge->fetchPopularModpacks(childId, query, std::move(cb));
            else cb(ContentError::InvalidRequest);
            break;
        case core::ContentProvider::Hangar:
            cb(ContentError::InvalidRequest);
            break;
        }
    }
}

void AggregatedPopularModpacksSource::cancel(const QString& operationId) {
    const auto it = jobs_.find(operationId);
    if (it == jobs_.end()) return;
    auto job = it->second;
    job->cancelled = true;
    for (const auto provider : job->targets) {
        const auto childId = operationId + QStringLiteral("#") + QString::fromStdString(core::contentProviderKey(provider));
        if (provider == core::ContentProvider::Modrinth && providers_.modrinth) providers_.modrinth->cancel(childId);
        if (provider == core::ContentProvider::Ftb && providers_.ftb) providers_.ftb->cancel(childId);
        if (provider == core::ContentProvider::Technic && providers_.technic) providers_.technic->cancel(childId);
        if (provider == core::ContentProvider::CurseForge && providers_.curseForge) providers_.curseForge->cancel(childId);
    }
}

} // namespace hustmcl::services
