#include <hustmcl/application/popular_modpacks.h>
#include <hustmcl/services/content_download_store.h>
#include <hustmcl/services/curseforge_content.h>
#include <hustmcl/services/file_acquirer.h>
#include <hustmcl/services/ftb_content.h>
#include <hustmcl/services/hangar_content.h>
#include <hustmcl/services/modrinth_content.h>
#include <hustmcl/services/multi_market_content.h>
#include <hustmcl/services/technic_content.h>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdlib>
#include <iostream>

using namespace hustmcl;
using namespace hustmcl::application;
using namespace hustmcl::services;

namespace {
void check(bool ok, const char* msg) {
    if (!ok) {
        std::cerr << "FAIL: " << msg << '\n';
        std::abort();
    }
}

struct FakeAcquirer final : FileAcquirer {
    QString cache;
    void acquire(const QString&, const QString&, const core::DownloadDescriptor&, Completion done) override {
        done({FileError::None, cache, false});
    }
    void cancel(const QString&) override {}
};

struct RouteResponse {
    int status = 200;
    QByteArray body;
    bool stall = false;
};
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    const QByteArray hangarJarPayload("hangar verified jar payload");
    const std::string hangarSha256 = QCryptographicHash::hash(hangarJarPayload, QCryptographicHash::Sha256).toHex().toStdString();
    const QByteArray mrpackPayload("modrinth pack payload");
    const std::string mrpackSha1 = QCryptographicHash::hash(mrpackPayload, QCryptographicHash::Sha1).toHex().toStdString();

    QTcpServer server;
    check(server.listen(QHostAddress::LocalHost), "listen");
    int cfStatus = 200;
    bool failDetails = false;
    QByteArray hangarTarget;
    bool stallRequests = false;
    QByteArray lastCfRequest;

    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (auto* socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                auto buf = socket->property("buf").toByteArray() + socket->readAll();
                const auto hdrEnd = buf.indexOf("\r\n\r\n");
                if (hdrEnd < 0) { socket->setProperty("buf", buf); return; }
                const auto firstLine = buf.left(buf.indexOf("\r\n"));
                const auto parts = firstLine.split(' ');
                const QByteArray target = parts.size() >= 2 ? parts[1] : QByteArray();
                if (stallRequests) return;

                RouteResponse resp;
                if (failDetails && (target.startsWith("/ftb/public/modpack/100") || target.startsWith("/technic/modpack/"))) {
                    resp.status = 503;
                } else if (target.startsWith("/modrinth/search")) {
                    resp.body = R"({"offset":0,"limit":8,"total_hits":1,"hits":[{"project_id":"1KVo5zza","project_type":"modpack","slug":"fabulously-optimized","title":"Fabulously Optimized","description":"Speedy pack","downloads":20000000,"latest_version":"ThPPp2Yh"}]})";
                } else if (target.startsWith("/modrinth/versions?")) {
                    QByteArray deps("[");
                    for (int i = 0; i < 260; ++i) {
                        if (i > 0) deps.append(',');
                        deps.append(R"({"project_id":"Dep00001","version_id":null,"dependency_type":"embedded"})");
                    }
                    deps.append(']');
                    resp.body = QByteArray(R"([{"id":"ThPPp2Yh","project_id":"1KVo5zza","name":"16.0.0","version_number":"16.0.0","version_type":"release","game_versions":["1.21.1"],"loaders":["fabric"],"files":[{"filename":"FO.mrpack","url":"https://cdn.modrinth.com/data/1KVo5zza/versions/ThPPp2Yh/FO.mrpack","size":)") +
                                QByteArray::number(mrpackPayload.size()) + R"(,"primary":true,"hashes":{"sha1":")" +
                                QByteArray::fromStdString(mrpackSha1) + R"("}}],"dependencies":)" + deps + "}]";
                } else if (target.startsWith("/cf/mods/search")) {
                    lastCfRequest = buf;
                    resp.status = cfStatus;
                    resp.body = R"({"data":[{"id":394468,"slug":"rlcraft","name":"RLCraft CF","summary":"Hardcore CF pack","downloadCount":15000000,"links":{"websiteUrl":"https://www.curseforge.com/minecraft/modpacks/rlcraft"},"latestFiles":[{"id":555001,"modId":394468,"displayName":"RLCraft 2.9.3","fileName":"RLCraft-2.9.3.zip","releaseType":1,"fileLength":2048,"downloadUrl":"https://edge.forgecdn.net/files/555/1/RLCraft-2.9.3.zip","hashes":[{"value":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","algo":1}],"gameVersions":["1.12.2","Forge"],"dependencies":[]}]},{"id":394469,"slug":"optout","name":"OptOut Pack","summary":"Author disabled CDN","downloadCount":5000,"links":{"websiteUrl":"https://www.curseforge.com/minecraft/modpacks/optout"},"latestFiles":[{"id":555002,"modId":394469,"displayName":"OptOut 1.0","fileName":"OptOut-1.0.zip","releaseType":1,"fileLength":1024,"downloadUrl":null,"hashes":[],"gameVersions":["1.20.1","Forge"],"dependencies":[]}]}],"pagination":{"index":0,"pageSize":8,"resultCount":2,"totalCount":2}})";
                } else if (target.startsWith("/cf/mods/394468/files")) {
                    lastCfRequest = buf;
                    resp.status = cfStatus;
                    resp.body = R"({"data":[{"id":555001,"modId":394468,"displayName":"RLCraft 2.9.3","fileName":"RLCraft-2.9.3.zip","releaseType":1,"fileLength":2048,"downloadUrl":"https://edge.forgecdn.net/files/555/1/RLCraft-2.9.3.zip","hashes":[{"value":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","algo":1}],"gameVersions":["1.12.2","Forge"],"dependencies":[{"modId":306612,"relationType":3}]}]})";
                } else if (target.startsWith("/hangar/projects/ViaBackwards/versions")) {
                    resp.body = QByteArray(R"({"pagination":{"limit":25,"offset":0,"count":1},"result":[{"id":35974,"name":"5.13.0","channel":{"name":"Release"},"platformDependencies":{"PAPER":["1.21.1"],"VELOCITY":["1.19"]},"pluginDependencies":{"PAPER":[{"name":"ViaVersion","required":true}]},"downloads":{"PAPER":{"downloadUrl":"https://hangarcdn.papermc.io/plugins/ViaVersion/ViaBackwards/ViaBackwards-5.13.0.jar","externalUrl":null,"fileInfo":{"name":"ViaBackwards-5.13.0.jar","sizeBytes":)") +
                                QByteArray::number(hangarJarPayload.size()) + R"(,"sha256Hash":")" +
                                QByteArray::fromStdString(hangarSha256) + R"("}}}}]})";
                    if (target.contains("offset=0")) {
                        resp.body = R"({"pagination":{"limit":1,"offset":0,"count":2},"result":[{"id":35975,"name":"new","platformDependencies":{"PAPER":["1.22"]},"downloads":{}}]})";
                    } else {
                        resp.body.replace("\"offset\":0,\"count\":1", "\"offset\":1,\"count\":2");
                    }
                } else if (target.startsWith("/hangar/projects")) {
                    hangarTarget = target;
                    resp.body = R"({"pagination":{"limit":20,"offset":0,"count":1},"result":[{"id":12,"name":"ViaBackwards","namespace":{"owner":"ViaVersion","slug":"ViaBackwards"},"description":"Allow older clients","stats":{"downloads":783395}}]})";
                } else if (target.startsWith("/hangarcdn/plugins/ViaVersion/ViaBackwards/ViaBackwards-5.13.0.jar")) {
                    resp.body = hangarJarPayload;
                } else if (target.startsWith("/ftb/public/modpack/popular/installs/") || target.startsWith("/ftb/public/modpack/search/")) {
                    resp.body = target.endsWith("/50") && !failDetails
                        ? R"({"status":"success","packs":[100,101]})"
                        : R"({"status":"success","packs":[100]})";
                } else if (target.startsWith("/ftb/public/modpack/100")) {
                    resp.body = R"({"status":"success","id":100,"name":"FTB StoneBlock 3","slug":"ftb-stoneblock-3","synopsis":"Subterranean world","installs":2534469,"versions":[{"id":100638,"name":"1.11.7","type":"release","private":false,"targets":[{"type":"game","name":"minecraft","version":"1.18.2"},{"type":"modloader","name":"forge","version":"40.2.34"}]}]})";
                } else if (target.startsWith("/technic/trending") || target.startsWith("/technic/search")) {
                    resp.body = R"({"modpacks":[{"slug":"shivaxi-rlcraft","name":"RLCraft","url":"https://www.technicpack.net/modpack/shivaxi-rlcraft"},{"slug":"tc-redux","name":"The Classic Pack","url":"https://www.technicpack.net/modpack/tc-redux"}]})";
                } else if (target.startsWith("/technic/modpack/shivaxi-rlcraft")) {
                    resp.body = R"({"name":"shivaxi-rlcraft","displayName":"RLCraft","description":"Hardcore pack","minecraft":"1.12.2","version":"2.9.3","url":"https://bhrepo.com/packs/rlcraft/modpack.zip","solder":null,"installs":1109459,"platformUrl":"https://www.technicpack.net/modpack/shivaxi-rlcraft"})";
                } else if (target.startsWith("/technic/modpack/tc-redux")) {
                    resp.body = R"({"name":"tc-redux","displayName":"The Classic Pack","description":"Solder pack","minecraft":"1.12.2","version":"3.3.6","url":null,"solder":"https://technicsolder.noble-mc.net/api/","installs":365578,"platformUrl":"https://www.technicpack.net/modpack/tc-redux"})";
                } else {
                    resp.status = 404;
                    resp.body = R"({"error":"not found"})";
                }

                socket->write("HTTP/1.1 " + QByteArray::number(resp.status) + " OK\r\nContent-Length: " +
                              QByteArray::number(resp.body.size()) + "\r\nConnection: close\r\n\r\n" + resp.body);
                socket->disconnectFromHost();
            });
        }
    });

    const QString host = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    ModrinthContentSource modrinth({QUrl(host + QStringLiteral("/modrinth/")), 1500, true});
    CurseForgeContentSource cfNoKey({QUrl(host + QStringLiteral("/cf/")), QString(), 1500, true});
    CurseForgeContentSource cfWithKey({QUrl(host + QStringLiteral("/cf/")), QStringLiteral("test-user-cf-key"), 1500, true});
    HangarContentSource hangar({QUrl(host + QStringLiteral("/hangar/")), 1500, true});
    FtbContentSource ftb({QUrl(host + QStringLiteral("/ftb/")), 1500, true});
    TechnicContentSource technic({QUrl(host + QStringLiteral("/technic/")), 1500, true});

    // 1. CurseForge without API key fails cleanly without hitting network
    {
        QEventLoop loop;
        ContentResult<core::ContentPage> out = ContentError::Network;
        core::ContentQuery q;
        q.provider = core::ContentProvider::CurseForge;
        q.kind = core::ContentKind::Modpack;
        cfNoKey.search("cf-nokey", q, [&](auto r) { out = std::move(r); loop.quit(); });
        check(std::holds_alternative<ContentError>(out) && std::get<ContentError>(out) == ContentError::ApiKeyRequired,
              "curseforge missing api key");
        check(lastCfRequest.isEmpty(), "no network call when api key missing");
    }

    // 2. CurseForge with API key sends x-api-key, handles opt-out without fabricating URL, maps 403 -> ApiKeyRequired
    {
        QEventLoop loop;
        bool done = false;
        ContentResult<std::vector<core::PopularModpack>> out = ContentError::Network;
        core::PopularModpacksQuery pq;
        pq.limitPerProvider = 8;
        cfWithKey.fetchPopularModpacks("cf-pop", pq, [&](auto r) { out = std::move(r); done = true; loop.quit(); });
        if (!done) loop.exec();
        check(std::holds_alternative<std::vector<core::PopularModpack>>(out), "cf popular fetch");
        check(lastCfRequest.toLower().contains("x-api-key: test-user-cf-key"), "cf sends api key");
        const auto& packs = std::get<std::vector<core::PopularModpack>>(out);
        check(packs.size() == 2, "cf 2 packs parsed");
        check(packs[0].directDownloadSupported && packs[0].downloadUrl == "https://edge.forgecdn.net/files/555/1/RLCraft-2.9.3.zip",
              "cf direct archive link");
        check(!packs[1].directDownloadSupported && packs[1].linkKind == core::DownloadLinkKind::ProjectPage,
              "cf opt-out falls back to project page without fabricating CDN url");

        cfStatus = 403;
        done = false;
        cfWithKey.fetchPopularModpacks("cf-403", pq, [&](auto r) { out = std::move(r); done = true; loop.quit(); });
        if (!done) loop.exec();
        check(std::holds_alternative<ContentError>(out) && std::get<ContentError>(out) == ContentError::ApiKeyRequired,
              "cf 403 maps to ApiKeyRequired");
        cfStatus = 200;
    }

    // 3. MultiMarketContentSource routes across Hangar, FTB, Technic, CurseForge
    MultiMarketContentSource router({&modrinth, &cfWithKey, &hangar, &ftb, &technic});
    auto runSearch = [&](const core::ContentQuery& q) {
        QEventLoop loop;
        bool done = false;
        ContentResult<core::ContentPage> out = ContentError::Network;
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        router.search("route-s", q, [&](auto r) { out = std::move(r); done = true; loop.quit(); });
        if (!done) loop.exec();
        check(done, "router search settles");
        return out;
    };
    auto runVersions = [&](const std::string& pid, const core::ContentQuery& q) {
        QEventLoop loop;
        bool done = false;
        ContentResult<std::vector<core::ContentVersion>> out = ContentError::Network;
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        router.versions("route-v", pid, q, [&](auto r) { out = std::move(r); done = true; loop.quit(); });
        if (!done) loop.exec();
        check(done, "router versions settles");
        return out;
    };

    // Hangar search + versions + SHA-256 download store verification
    {
        core::ContentQuery hq{"via", "1.21.1", "paper", 0, 20, core::ContentProvider::Hangar, core::ContentKind::Plugin, core::ContentSort::Downloads};
        hq.text.clear();
        hq.sort = core::ContentSort::Updated;
        auto pageRes = runSearch(hq);
        check(hangarTarget.contains("sort=-updated"), "honor updated sort for blank query");
        check(std::holds_alternative<core::ContentPage>(pageRes), "hangar search");
        const auto& hp = std::get<core::ContentPage>(pageRes).projects.front();
        check(hp.id == "ViaBackwards" && hp.provider == core::ContentProvider::Hangar, "hangar project id");

        auto verRes = runVersions(hp.id, hq);
        check(std::holds_alternative<std::vector<core::ContentVersion>>(verRes), "hangar versions");
        check(std::get<std::vector<core::ContentVersion>>(verRes).size() == 1, "older Hangar page reached");
        auto other = hq;
        other.gameVersion = "1.19";
        check(std::get<std::vector<core::ContentVersion>>(runVersions(hp.id, other)).empty(), "no cross-platform match");
        const auto& hv = std::get<std::vector<core::ContentVersion>>(verRes).front();
        check(hv.files.size() == 1 && hv.files.front().sha256 == hangarSha256, "hangar sha256 parsed");
        check(hv.dependencies.size() == 1 && hv.dependencies.front().type == "required", "hangar required dep");

        QTemporaryDir root;
        check(root.isValid(), "temp root");
        FakeAcquirer fakeAcquirer;
        QtContentDownloadStore::Options storeOpts;
        storeOpts.timeoutMs = 2000;
        storeOpts.allowLoopbackHttp = true;
        storeOpts.hangarCdnOverride = QUrl(host + QStringLiteral("/hangarcdn/"));
        QtContentDownloadStore store(root.path(), fakeAcquirer, storeOpts);

        ContentDownloadRequest req;
        req.projectId = hp.id;
        req.versionId = hv.id;
        req.file = hv.files.front();
        req.provider = core::ContentProvider::Hangar;
        req.kind = core::ContentKind::Plugin;

        auto doAcquire = [&](const ContentDownloadRequest& r) {
            QEventLoop loop;
            bool done = false;
            ContentResult<ContentDownloadResult> out = ContentError::Network;
            QTimer::singleShot(3000, &loop, &QEventLoop::quit);
            store.acquire("hangar-dl", r, [&](auto res) { out = std::move(res); done = true; loop.quit(); });
            if (!done) loop.exec();
            check(done, "hangar download settles");
            return out;
        };

        auto first = doAcquire(req);
        check(std::holds_alternative<ContentDownloadResult>(first), "hangar sha256 download ok");
        const auto dlPath = std::get<ContentDownloadResult>(first).path;
        check(dlPath.endsWith("content-downloads/hangar/ViaBackwards/35974/ViaBackwards-5.13.0.jar"), "hangar isolated path");
        check(!std::get<ContentDownloadResult>(first).reused, "first hangar download not reused");

        auto second = doAcquire(req);
        check(std::holds_alternative<ContentDownloadResult>(second) && std::get<ContentDownloadResult>(second).reused,
              "second hangar download reuses verified file");

        { QFile tamper(dlPath); check(tamper.open(QIODevice::WriteOnly | QIODevice::Truncate), "tamper open"); tamper.write("corrupted"); }
        auto conflict = doAcquire(req);
        check(std::holds_alternative<ContentError>(conflict) && std::get<ContentError>(conflict) == ContentError::Conflict,
              "hangar conflict refuses overwrite");

        auto badHashReq = req;
        badHashReq.versionId = "35975";
        badHashReq.file.sha256 = std::string(64, '0');
        auto integrity = doAcquire(badHashReq);
        check(std::holds_alternative<ContentError>(integrity) && std::get<ContentError>(integrity) == ContentError::Integrity,
              "hangar sha256 mismatch rejected");
    }

    // FTB + Technic search & versions via router
    {
        core::ContentQuery ftbQ{"", "", "", 0, 10, core::ContentProvider::Ftb, core::ContentKind::Modpack, core::ContentSort::Downloads};
        ftbQ.limit = 1;
        auto ftbPage = runSearch(ftbQ);
        check(std::get<core::ContentPage>(ftbPage).total == 2, "FTB next page available");
        check(std::holds_alternative<core::ContentPage>(ftbPage) && std::get<core::ContentPage>(ftbPage).projects.size() == 1, "ftb search");
        auto ftbVers = runVersions("100", ftbQ);
        check(std::holds_alternative<std::vector<core::ContentVersion>>(ftbVers), "ftb versions");
        const auto& fv = std::get<std::vector<core::ContentVersion>>(ftbVers).front();
        check(fv.linkKind == core::DownloadLinkKind::ManifestApi &&
              fv.downloadUrl == "https://api.feed-the-beast.com/v1/modpacks/public/modpack/100/100638", "ftb manifest link");

        core::ContentQuery techQ{"", "", "", 0, 10, core::ContentProvider::Technic, core::ContentKind::Modpack, core::ContentSort::Downloads};
        failDetails = true;
        check(std::get<ContentError>(runSearch(ftbQ)) == ContentError::Network, "FTB details failure");
        check(std::get<ContentError>(runSearch(techQ)) == ContentError::Network, "Technic details failure");
        failDetails = false;
        auto techPage = runSearch(techQ);
        check(std::holds_alternative<core::ContentPage>(techPage) && std::get<core::ContentPage>(techPage).projects.size() == 2, "technic search");
        auto techVers = runVersions("shivaxi-rlcraft", techQ);
        check(std::holds_alternative<std::vector<core::ContentVersion>>(techVers), "technic versions");
        check(std::get<std::vector<core::ContentVersion>>(techVers).front().linkKind == core::DownloadLinkKind::DirectArchive, "technic direct zip");
        auto solderVers = runVersions("tc-redux", techQ);
        check(std::holds_alternative<std::vector<core::ContentVersion>>(solderVers), "technic solder versions");
        check(std::get<std::vector<core::ContentVersion>>(solderVers).front().linkKind == core::DownloadLinkKind::ManifestApi, "technic solder manifest");
    }

    // 4. AggregatedPopularModpacksSource concurrently aggregates Modrinth + FTB + Technic + CurseForge (no-key tolerated!)
    {
        AggregatedPopularModpacksSource agg({&modrinth, &ftb, &technic, &cfNoKey});
        QEventLoop loop;
        bool done = false;
        ContentResult<PopularModpacksBatch> out = ContentError::Network;
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);
        core::PopularModpacksQuery pq;
        pq.limitPerProvider = 8;
        agg.fetch("agg-1", pq, [&](auto res) { out = std::move(res); done = true; loop.quit(); });
        if (!done) loop.exec();
        check(done && std::holds_alternative<PopularModpacksBatch>(out), "aggregated fetch succeeds with partial cf api-key");
        const auto& batch = std::get<PopularModpacksBatch>(out);
        check(batch.statuses.size() == 4, "4 provider statuses");
        check(batch.packs.size() == 4, "1 modrinth + 1 ftb + 2 technic packs");
        bool cfMarkedMissingKey = false;
        for (const auto& st : batch.statuses) {
            if (st.provider == core::ContentProvider::CurseForge && st.error == ContentError::ApiKeyRequired) {
                cfMarkedMissingKey = true;
            }
        }
        check(cfMarkedMissingKey, "curseforge ApiKeyRequired recorded in statuses");

        // Verify ranking via PopularModpacksController + Modrinth .mrpack download
        QTemporaryDir root;
        check(root.isValid(), "mrpack root");
        FakeAcquirer fakeAcq;
        fakeAcq.cache = QDir(root.path()).filePath("cached-mrpack");
        { QFile f(fakeAcq.cache); check(f.open(QIODevice::WriteOnly) && f.write(mrpackPayload) == mrpackPayload.size(), "write mrpack cache"); }
        QtContentDownloadStore store(root.path(), fakeAcq);
        PopularModpacksController popCtrl(agg, store);
        {
            QEventLoop ploop;
            QObject::connect(&popCtrl, &PopularModpacksController::changed, &ploop, [&](const auto& snap) {
                if (snap.phase == PopularModpacksPhase::Ready || snap.phase == PopularModpacksPhase::Failed) ploop.quit();
            });
            check(popCtrl.refresh(pq), "controller refresh");
            if (popCtrl.snapshot().phase == PopularModpacksPhase::Loading) ploop.exec();
            check(popCtrl.snapshot().phase == PopularModpacksPhase::Ready, "controller ready");
            check(popCtrl.snapshot().packs.front().provider == core::ContentProvider::Modrinth, "top pack is modrinth");
            check(popCtrl.snapshot().packs.front().importSupported, "modrinth mrpack import supported");
        }
        {
            QEventLoop dloop;
            QObject::connect(&popCtrl, &PopularModpacksController::changed, &dloop, [&](const auto& snap) {
                if (snap.phase == PopularModpacksPhase::Downloaded || snap.phase == PopularModpacksPhase::Failed) dloop.quit();
            });
            check(popCtrl.downloadSelected(), "controller download mrpack");
            if (popCtrl.snapshot().phase == PopularModpacksPhase::Downloading) dloop.exec();
            check(popCtrl.snapshot().phase == PopularModpacksPhase::Downloaded, "mrpack downloaded");
            check(popCtrl.snapshot().downloadPath.endsWith("content-downloads/modrinth/1KVo5zza/ThPPp2Yh/FO.mrpack"),
                  "mrpack published path");
        }
    }

    // 5. Cancellation of stalled aggregated popular fetch settles cleanly
    {
        stallRequests = true;
        AggregatedPopularModpacksSource agg({&modrinth, &ftb, &technic, &cfNoKey});
        QEventLoop loop;
        bool done = false;
        ContentResult<PopularModpacksBatch> out = ContentError::Network;
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        agg.fetch("agg-cancel", {}, [&](auto res) { out = std::move(res); done = true; loop.quit(); });
        agg.cancel("agg-cancel");
        if (!done) loop.exec();
        check(done && std::holds_alternative<ContentError>(out) && std::get<ContentError>(out) == ContentError::Cancelled,
              "aggregated cancel settles cleanly");
        stallRequests = false;
    }

    std::cout << "multi-market services scenarios passed\n";
    return 0;
}
