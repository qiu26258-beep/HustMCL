#include <hustmcl/application/popular_modpacks.h>
#include <hustmcl/services/content_download_store.h>
#include <hustmcl/services/curseforge_content.h>
#include <hustmcl/services/file_acquirer.h>
#include <hustmcl/services/ftb_content.h>
#include <hustmcl/services/modrinth_content.h>
#include <hustmcl/services/multi_market_content.h>
#include <hustmcl/services/technic_content.h>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <iostream>

using namespace hustmcl;
using namespace hustmcl::application;
using namespace hustmcl::services;

namespace {
QString linkKindName(core::DownloadLinkKind kind) {
    switch (kind) {
    case core::DownloadLinkKind::DirectArchive: return QStringLiteral("direct_archive");
    case core::DownloadLinkKind::ManifestApi: return QStringLiteral("manifest_api");
    case core::DownloadLinkKind::ProjectPage: return QStringLiteral("project_page");
    }
    return QStringLiteral("unknown");
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QString downloadRoot = argc >= 2 ? QDir::cleanPath(QString::fromLocal8Bit(argv[1])) : QString();
    if (!downloadRoot.isEmpty() && (!QDir::isAbsolutePath(downloadRoot) || !QDir().mkpath(downloadRoot))) {
        std::cerr << "invalid download root\n";
        return 2;
    }

    ModrinthContentSource modrinth({});
    FtbContentSource ftb({});
    TechnicContentSource technic({});
    CurseForgeContentSource::Options cfOptions;
    cfOptions.apiKey = CurseForgeContentSource::apiKeyFromEnvironment();
    CurseForgeContentSource curseForge(cfOptions);
    AggregatedPopularModpacksSource popularSource({&modrinth, &ftb, &technic, &curseForge});

    QtFileAcquirer acquirer({30000, false});
    const QString storeRoot = downloadRoot.isEmpty() ? QDir::tempPath() : downloadRoot;
    QtContentDownloadStore store(storeRoot, acquirer);
    PopularModpacksController controller(popularSource, store);

    auto waitTerminal = [&](const std::function<bool()>& action) {
        QEventLoop loop;
        bool done = false;
        const auto conn = QObject::connect(&controller, &PopularModpacksController::changed, &loop, [&](const auto& snap) {
            if (snap.phase == PopularModpacksPhase::Ready || snap.phase == PopularModpacksPhase::Downloaded ||
                snap.phase == PopularModpacksPhase::Failed || snap.phase == PopularModpacksPhase::Cancelled) {
                done = true;
                loop.quit();
            }
        });
        QTimer::singleShot(45000, &loop, &QEventLoop::quit);
        if (!action()) {
            QObject::disconnect(conn);
            return false;
        }
        if (!done) loop.exec();
        QObject::disconnect(conn);
        return done;
    };

    core::PopularModpacksQuery query;
    query.limitPerProvider = 5;
    if (!waitTerminal([&] { return controller.refresh(query); }) ||
        controller.snapshot().phase != PopularModpacksPhase::Ready) {
        std::cerr << "popular modpacks fetch failed, error=" << static_cast<int>(controller.snapshot().error) << '\n';
        return 4;
    }

    const auto snap = controller.snapshot();
    QJsonArray statusesJson;
    for (const auto& st : snap.statuses) {
        statusesJson.append(QJsonObject{
            {QStringLiteral("provider"), QString::fromStdString(core::contentProviderKey(st.provider))},
            {QStringLiteral("error"), static_cast<int>(st.error)},
            {QStringLiteral("count"), st.count},
        });
    }

    QJsonArray packsJson;
    for (const auto& p : snap.packs) {
        QJsonArray mc;
        for (const auto& v : p.gameVersions) mc.append(QString::fromStdString(v));
        QJsonArray loaders;
        for (const auto& l : p.loaders) loaders.append(QString::fromStdString(l));
        packsJson.append(QJsonObject{
            {QStringLiteral("provider"), QString::fromStdString(core::contentProviderKey(p.provider))},
            {QStringLiteral("id"), QString::fromStdString(p.id)},
            {QStringLiteral("title"), QString::fromStdString(p.title)},
            {QStringLiteral("downloads"), static_cast<qint64>(p.downloads)},
            {QStringLiteral("version"), QString::fromStdString(p.versionName)},
            {QStringLiteral("gameVersions"), mc},
            {QStringLiteral("loaders"), loaders},
            {QStringLiteral("downloadUrl"), QString::fromStdString(p.downloadUrl)},
            {QStringLiteral("linkKind"), linkKindName(p.linkKind)},
            {QStringLiteral("pageUrl"), QString::fromStdString(p.pageUrl)},
            {QStringLiteral("directDownloadSupported"), p.directDownloadSupported},
            {QStringLiteral("importSupported"), p.importSupported},
        });
    }

    QJsonObject report{
        {QStringLiteral("status"), QStringLiteral("passed")},
        {QStringLiteral("packCount"), static_cast<int>(snap.packs.size())},
        {QStringLiteral("statuses"), statusesJson},
        {QStringLiteral("packs"), packsJson},
        {QStringLiteral("gameModified"), false},
        {QStringLiteral("gameStarted"), false},
    };

    if (!downloadRoot.isEmpty()) {
        // Pick the smallest direct-downloadable Modrinth .mrpack to verify real download + reuse quickly.
        const core::PopularModpack* smallest = nullptr;
        for (const auto& p : snap.packs) {
            if (!p.directDownloadSupported || p.provider != core::ContentProvider::Modrinth) continue;
            if (!smallest || p.fileSize < smallest->fileSize) smallest = &p;
        }
        if (!smallest) {
            std::cerr << "no direct-downloadable modrinth modpack found\n";
            return 5;
        }
        if (!controller.selectPack(smallest->provider, QString::fromStdString(smallest->id)) ||
            !waitTerminal([&] { return controller.downloadSelected(); }) ||
            controller.snapshot().phase != PopularModpacksPhase::Downloaded) {
            std::cerr << "first modpack download failed, error=" << static_cast<int>(controller.snapshot().error) << '\n';
            return 6;
        }
        const auto firstPath = controller.snapshot().downloadPath;
        if (!waitTerminal([&] { return controller.downloadSelected(); }) ||
            controller.snapshot().phase != PopularModpacksPhase::Downloaded ||
            !controller.snapshot().reused || controller.snapshot().downloadPath != firstPath) {
            std::cerr << "second modpack reuse check failed\n";
            return 7;
        }
        report.insert(QStringLiteral("downloadedPack"), QString::fromStdString(smallest->title));
        report.insert(QStringLiteral("downloadPath"), firstPath);
        report.insert(QStringLiteral("reused"), true);
    }

    std::cout << QJsonDocument(report).toJson().constData();
    return 0;
}
