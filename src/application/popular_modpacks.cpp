#include <hustmcl/application/popular_modpacks.h>
#include <QPointer>
#include <QUuid>
#include <algorithm>

namespace hustmcl::application {
namespace {
ContentError primaryFailure(const std::vector<ProviderFetchStatus>& statuses) {
    ContentError fallback = ContentError::None;
    for (const auto& status : statuses) {
        if (status.error == ContentError::None) continue;
        if (status.error != ContentError::ApiKeyRequired) return status.error;
        if (fallback == ContentError::None) fallback = status.error;
    }
    return fallback;
}
} // namespace

PopularModpacksController::PopularModpacksController(PopularModpacksSource& source, ContentDownloadStore& files, QObject* parent)
    : QObject(parent), source_(source), files_(files) {}

PopularModpacksController::~PopularModpacksController() {
    const auto id = state_.taskId;
    state_.taskId.clear();
    source_.cancel(id);
    files_.cancel(id);
}

bool PopularModpacksController::fileBusy() const {
    return state_.phase == PopularModpacksPhase::Downloading || state_.phase == PopularModpacksPhase::Cancelling;
}

QString PopularModpacksController::begin(PopularModpacksPhase phase) {
    const auto old = state_.taskId;
    state_.taskId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    source_.cancel(old);
    state_.phase = phase;
    state_.error = ContentError::None;
    state_.downloadPath.clear();
    state_.reused = false;
    return state_.taskId;
}

void PopularModpacksController::fail(ContentError error) {
    state_.error = error;
    state_.phase = error == ContentError::Cancelled ? PopularModpacksPhase::Cancelled : PopularModpacksPhase::Failed;
    emit changed(state_);
}

bool PopularModpacksController::refresh(const core::PopularModpacksQuery& query) {
    if (fileBusy()) return false;
    if (!core::validPopularModpacksQuery(query)) {
        begin(PopularModpacksPhase::Failed);
        fail(ContentError::InvalidRequest);
        return false;
    }
    const auto id = begin(PopularModpacksPhase::Loading);
    state_.query = query;
    state_.packs.clear();
    state_.statuses.clear();
    state_.selectedPack.reset();
    emit changed(state_);

    const QPointer<PopularModpacksController> guard(this);
    source_.fetch(id, query, [guard, id](ContentResult<PopularModpacksBatch> result) {
        if (!guard || guard->state_.taskId != id ||
            (guard->state_.phase != PopularModpacksPhase::Loading &&
             guard->state_.phase != PopularModpacksPhase::Cancelling)) {
            return;
        }
        if (guard->state_.phase == PopularModpacksPhase::Cancelling) {
            guard->fail(ContentError::Cancelled);
            return;
        }
        if (const auto* err = std::get_if<ContentError>(&result)) {
            guard->fail(*err);
            return;
        }
        auto batch = std::get<PopularModpacksBatch>(std::move(result));
        auto ranked = core::rankPopularModpacks(std::move(batch.packs), guard->state_.query);
        guard->state_.statuses = std::move(batch.statuses);
        guard->state_.packs = std::move(ranked);
        const bool anySucceeded = std::any_of(guard->state_.statuses.begin(), guard->state_.statuses.end(),
            [](const ProviderFetchStatus& s) { return s.error == ContentError::None; });
        if (guard->state_.packs.empty() && !guard->state_.statuses.empty() && !anySucceeded) {
            guard->fail(primaryFailure(guard->state_.statuses));
            return;
        }
        if (!guard->state_.packs.empty()) {
            guard->state_.selectedPack = guard->state_.packs.front();
        }
        guard->state_.phase = PopularModpacksPhase::Ready;
        emit guard->changed(guard->state_);
    });
    return true;
}

bool PopularModpacksController::selectPack(core::ContentProvider provider, const QString& packId) {
    if (fileBusy() || state_.phase == PopularModpacksPhase::Loading) return false;
    const auto id = packId.toStdString();
    const auto found = std::find_if(state_.packs.begin(), state_.packs.end(), [&](const core::PopularModpack& item) {
        return item.provider == provider && item.id == id;
    });
    if (found == state_.packs.end()) return false;
    state_.selectedPack = *found;
    state_.downloadPath.clear();
    state_.reused = false;
    state_.error = ContentError::None;
    if (state_.phase == PopularModpacksPhase::Downloaded || state_.phase == PopularModpacksPhase::Cancelled ||
        state_.phase == PopularModpacksPhase::Failed) {
        state_.phase = PopularModpacksPhase::Ready;
    }
    emit changed(state_);
    return true;
}

bool PopularModpacksController::downloadSelected() {
    if (fileBusy() || state_.phase == PopularModpacksPhase::Loading || !state_.selectedPack) return false;
    const auto& pack = *state_.selectedPack;
    if (!pack.directDownloadSupported) return false;
    const auto file = core::toPopularModpackContentFile(pack);
    if (!file) return false;

    ContentDownloadRequest request;
    request.projectId = pack.id;
    request.versionId = pack.versionId;
    request.file = *file;
    request.provider = pack.provider;
    request.kind = core::ContentKind::Modpack;

    const auto id = begin(PopularModpacksPhase::Downloading);
    emit changed(state_);
    const QPointer<PopularModpacksController> guard(this);
    files_.acquire(id, request, [guard, id](ContentResult<ContentDownloadResult> result) {
        if (!guard || guard->state_.taskId != id || !guard->fileBusy()) return;
        if (const auto* err = std::get_if<ContentError>(&result)) {
            guard->fail(*err);
            return;
        }
        const auto value = std::get<ContentDownloadResult>(std::move(result));
        guard->state_.downloadPath = value.path;
        guard->state_.reused = value.reused;
        guard->state_.phase = PopularModpacksPhase::Downloaded;
        emit guard->changed(guard->state_);
    });
    return true;
}

bool PopularModpacksController::cancel(const QString& taskId) {
    if (taskId != state_.taskId ||
        (state_.phase != PopularModpacksPhase::Loading && state_.phase != PopularModpacksPhase::Downloading)) {
        return false;
    }
    const bool downloading = state_.phase == PopularModpacksPhase::Downloading;
    state_.phase = PopularModpacksPhase::Cancelling;
    emit changed(state_);
    if (downloading) files_.cancel(taskId); else source_.cancel(taskId);
    return true;
}

} // namespace hustmcl::application
