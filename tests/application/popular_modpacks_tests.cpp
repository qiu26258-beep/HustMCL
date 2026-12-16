#include <hustmcl/application/popular_modpacks.h>
#include <QCoreApplication>
#include <cstdlib>
#include <iostream>

using namespace hustmcl;
using namespace application;

namespace {
void check(bool ok, const char* msg) {
    if (!ok) {
        std::cerr << "FAIL: " << msg << '\n';
        std::abort();
    }
}

struct FakePopularSource final : PopularModpacksSource {
    std::function<void(ContentResult<PopularModpacksBatch>)> done;
    core::PopularModpacksQuery lastQuery;
    QString lastId;
    int calls = 0;
    int cancels = 0;

    void fetch(const QString& opId, const core::PopularModpacksQuery& q,
               std::function<void(ContentResult<PopularModpacksBatch>)> cb) override {
        ++calls;
        lastId = opId;
        lastQuery = q;
        done = std::move(cb);
    }
    void cancel(const QString&) override { ++cancels; }
};

struct FakeStore final : ContentDownloadStore {
    std::function<void(ContentResult<ContentDownloadResult>)> done;
    ContentDownloadRequest lastRequest;
    int calls = 0;
    int cancels = 0;

    void acquire(const QString&, const ContentDownloadRequest& req,
                 std::function<void(ContentResult<ContentDownloadResult>)> cb) override {
        ++calls;
        lastRequest = req;
        done = std::move(cb);
    }
    void cancel(const QString&) override { ++cancels; }
};

core::PopularModpack makeModrinthPack() {
    core::PopularModpack pack;
    pack.provider = core::ContentProvider::Modrinth;
    pack.id = "1KVo5zza";
    pack.slug = "fabulously-optimized";
    pack.title = "Fabulously Optimized";
    pack.description = "Optimization pack";
    pack.downloads = 20000000;
    pack.versionId = "ThPPp2Yh";
    pack.versionName = "16.0.0";
    pack.gameVersions = {"1.21.1"};
    pack.loaders = {"fabric"};
    pack.downloadUrl = "https://cdn.modrinth.com/data/1KVo5zza/versions/ThPPp2Yh/FO.mrpack";
    pack.linkKind = core::DownloadLinkKind::DirectArchive;
    pack.fileName = "FO.mrpack";
    pack.sha1 = std::string(40, 'a');
    pack.fileSize = 172870;
    pack.pageUrl = "https://modrinth.com/modpack/fabulously-optimized";
    pack.directDownloadSupported = true;
    pack.importSupported = true;
    return pack;
}

core::PopularModpack makeFtbPack() {
    core::PopularModpack pack;
    pack.provider = core::ContentProvider::Ftb;
    pack.id = "100";
    pack.slug = "ftb-stoneblock-3";
    pack.title = "FTB StoneBlock 3";
    pack.description = "Stone world";
    pack.downloads = 2500000;
    pack.versionId = "100638";
    pack.versionName = "1.11.7";
    pack.gameVersions = {"1.18.2"};
    pack.loaders = {"forge"};
    pack.downloadUrl = "https://api.feed-the-beast.com/v1/modpacks/public/modpack/100/100638";
    pack.linkKind = core::DownloadLinkKind::ManifestApi;
    pack.pageUrl = "https://www.feed-the-beast.com/modpacks/100-ftb-stoneblock-3";
    pack.directDownloadSupported = false;
    pack.importSupported = false;
    return pack;
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    FakePopularSource source;
    FakeStore store;
    PopularModpacksController controller(source, store);

    // Invalid query rejected before calling source
    core::PopularModpacksQuery invalid;
    invalid.provider = core::ContentProvider::Hangar;
    check(!controller.refresh(invalid), "reject hangar for popular modpacks");
    check(controller.snapshot().phase == PopularModpacksPhase::Failed &&
          controller.snapshot().error == ContentError::InvalidRequest, "invalid request state");
    check(source.calls == 0, "invalid query does not call source");

    // Stale fetch completion is ignored when refreshed again
    check(controller.refresh(), "first refresh");
    auto staleDone = source.done;
    check(controller.refresh(), "second refresh supersedes first");
    PopularModpacksBatch batch;
    batch.packs = {makeFtbPack(), makeModrinthPack()};
    batch.statuses = {
        {core::ContentProvider::Modrinth, ContentError::None, 1},
        {core::ContentProvider::Ftb, ContentError::None, 1},
        {core::ContentProvider::CurseForge, ContentError::ApiKeyRequired, 0},
        {core::ContentProvider::Technic, ContentError::Timeout, 0},
    };
    staleDone(batch);
    check(controller.snapshot().phase == PopularModpacksPhase::Loading, "stale fetch ignored");

    // Partial failure still succeeds when at least one market returned packs, sorted by downloads desc
    source.done(batch);
    check(controller.snapshot().phase == PopularModpacksPhase::Ready, "partial failure still ready");
    check(controller.snapshot().packs.size() == 2, "two packs ranked");
    check(controller.snapshot().packs[0].provider == core::ContentProvider::Modrinth, "modrinth ranked first");
    check(controller.snapshot().selectedPack.has_value() &&
          controller.snapshot().selectedPack->id == "1KVo5zza", "auto-selects top pack");
    check(controller.snapshot().statuses.size() == 4, "per-provider statuses preserved");

    // Selecting link-only FTB pack blocks direct store download
    check(controller.selectPack(core::ContentProvider::Ftb, "100"), "select FTB pack");
    check(!controller.downloadSelected() && store.calls == 0, "link-only FTB pack does not call store");

    // Selecting Modrinth .mrpack pack enables verified direct download and locks mutations
    check(controller.selectPack(core::ContentProvider::Modrinth, "1KVo5zza"), "select Modrinth pack");
    check(controller.downloadSelected(), "start Modrinth mrpack download");
    check(store.calls == 1 && store.lastRequest.kind == core::ContentKind::Modpack &&
          store.lastRequest.provider == core::ContentProvider::Modrinth, "request metadata");
    check(!controller.refresh(), "refresh locked while downloading");
    check(!controller.selectPack(core::ContentProvider::Ftb, "100"), "selection locked while downloading");

    // Cancellation waits for store settlement
    const auto dlTaskId = controller.snapshot().taskId;
    check(!controller.cancel("wrong-id"), "wrong task id rejected");
    check(controller.cancel(dlTaskId), "cancel download");
    check(controller.snapshot().phase == PopularModpacksPhase::Cancelling && store.cancels == 1, "cancelling phase");
    store.done(ContentError::Cancelled);
    check(controller.snapshot().phase == PopularModpacksPhase::Cancelled, "cancelled settled");

    // Retry download and complete
    check(controller.downloadSelected(), "retry download");
    store.done(ContentDownloadResult{"D:/packs/FO.mrpack", true});
    check(controller.snapshot().phase == PopularModpacksPhase::Downloaded &&
          controller.snapshot().downloadPath == "D:/packs/FO.mrpack" &&
          controller.snapshot().reused, "downloaded state");

    // All providers failing reports Failed while preserving statuses
    check(controller.refresh(), "refresh for all-fail");
    PopularModpacksBatch allFailed;
    allFailed.statuses = {
        {core::ContentProvider::Modrinth, ContentError::Network, 0},
        {core::ContentProvider::CurseForge, ContentError::ApiKeyRequired, 0},
    };
    source.done(allFailed);
    check(controller.snapshot().phase == PopularModpacksPhase::Failed &&
          controller.snapshot().error == ContentError::Network &&
          controller.snapshot().statuses.size() == 2, "all-fail prefers network over api key");

    // Loading cancellation
    check(controller.refresh(), "refresh for cancel");
    check(controller.cancel(controller.snapshot().taskId), "cancel loading");
    source.done(batch);
    check(controller.snapshot().phase == PopularModpacksPhase::Cancelled, "loading cancel settled");

    // Destruction safety
    {
        PopularModpacksController temp(source, store);
        check(temp.refresh(), "temp refresh");
    }
    source.done(batch);

    std::cout << "popular modpacks controller scenarios passed\n";
    return 0;
}
