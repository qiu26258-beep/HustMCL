#include <hustmcl/application/content_market.h>
#include <QCoreApplication>
#include <cstdlib>
#include <iostream>
using namespace hustmcl;
using namespace application;
void check(bool ok) { if(!ok) std::abort(); }
struct Source:ContentSource {
    std::function<void(ContentResult<core::ContentPage>)> searchDone;
    std::function<void(ContentResult<std::vector<core::ContentVersion>>)> versionsDone;
    core::ContentQuery lastQuery;
    int searches=0,lists=0,cancels=0;
    void search(const QString&,const core::ContentQuery& q,decltype(searchDone) done) override { ++searches; lastQuery=q; searchDone=std::move(done); }
    void versions(const QString&,const std::string&,const core::ContentQuery& q,decltype(versionsDone) done) override { ++lists; lastQuery=q; versionsDone=std::move(done); }
    void cancel(const QString&) override { ++cancels; }
};
struct Files:ContentDownloadStore {
    std::function<void(ContentResult<ContentDownloadResult>)> done;
    ContentDownloadRequest lastRequest;
    int calls=0,cancels=0;
    void acquire(const QString&,const ContentDownloadRequest& r,decltype(done) callback) override { ++calls; lastRequest=r; done=std::move(callback); }
    void cancel(const QString&) override { ++cancels; }
};
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    Source source; Files files; ContentController controller(source,files);
    core::ContentQuery q{"sodium","1.20.1","fabric",0,20};
    core::ContentProject p{core::ContentProvider::Modrinth,"Project1","sodium","Sodium","description",1};
    core::ContentPage page{{p},0,20,1};
    core::ContentFile f{"sodium.jar",{"https://cdn.modrinth.com/data/a.jar",std::string(40,'a'),12},true};
    core::ContentVersion v{"Version1",p.id,"one","1","release",{"1.20.1"},{"fabric"},{f},{}};
    check(controller.search(q)); auto stale=source.searchDone;
    check(controller.search(q)); stale(page); check(controller.snapshot().phase==ContentPhase::Searching);
    source.searchDone(page); check(controller.snapshot().page.projects.size()==1);
    check(!controller.selectProject("unknown")); check(controller.selectProject("Project1"));
    auto bad=v; bad.loaders={"forge"}; source.versionsDone(std::vector<core::ContentVersion>{bad});
    check(controller.snapshot().versions.empty()); check(!controller.download("Version1") && files.calls==0);
    check(controller.selectProject("Project1")); source.versionsDone(std::vector<core::ContentVersion>{v});
    check(controller.download("Version1")); check(files.calls==1 && files.lastRequest.provider==core::ContentProvider::Modrinth);
    check(!controller.search(q) && !controller.selectProject("Project1") && !controller.download("Version1"));
    check(!controller.cancel("stale")); check(controller.cancel(controller.snapshot().taskId));
    check(controller.snapshot().phase==ContentPhase::Cancelling && files.cancels==1);
    files.done(ContentError::Cancelled); check(controller.snapshot().phase==ContentPhase::Cancelled);
    check(controller.download("Version1")); files.done(ContentDownloadResult{"download.jar",false});
    check(controller.snapshot().phase==ContentPhase::Downloaded && controller.snapshot().downloadPath=="download.jar");
    auto oldDownload=files.done; oldDownload(ContentError::Integrity); check(controller.snapshot().phase==ContentPhase::Downloaded);
    check(controller.search(q)); check(controller.cancel(controller.snapshot().taskId)); source.searchDone(page);
    check(controller.snapshot().phase==ContentPhase::Cancelled);
    auto invalid=q; invalid.loader="bad"; check(!controller.search(invalid)); check(controller.snapshot().error==ContentError::InvalidRequest);

    // Multi-market Hangar plugin search + SHA-256 download propagation
    core::ContentQuery hangarQ{"via","1.21.1","paper",0,20,core::ContentProvider::Hangar,core::ContentKind::Plugin,core::ContentSort::Downloads};
    check(controller.search(hangarQ));
    core::ContentProject hp;
    hp.provider=core::ContentProvider::Hangar; hp.id="ViaBackwards"; hp.slug="ViaVersion/ViaBackwards"; hp.title="ViaBackwards"; hp.kind=core::ContentKind::Plugin;
    source.searchDone(core::ContentPage{{hp},0,20,1});
    check(controller.selectProject("ViaBackwards"));
    core::ContentFile hf; hf.name="ViaBackwards-5.13.0.jar"; hf.primary=true; hf.sha256=std::string(64,'b');
    hf.download={"https://hangarcdn.papermc.io/plugins/ViaVersion/ViaBackwards/5.13.0.jar","",1440114};
    core::ContentVersion hv; hv.id="35974"; hv.projectId="ViaBackwards"; hv.name="5.13.0"; hv.number="5.13.0"; hv.releaseType="release";
    hv.gameVersions={"1.21.1"}; hv.loaders={"paper"}; hv.files={hf}; hv.provider=core::ContentProvider::Hangar; hv.downloadUrl=hf.download.url;
    source.versionsDone(std::vector<core::ContentVersion>{hv});
    check(controller.snapshot().versions.size()==1);
    check(controller.download("35974"));
    check(files.lastRequest.provider==core::ContentProvider::Hangar && files.lastRequest.kind==core::ContentKind::Plugin);
    files.done(ContentDownloadResult{"hangar.jar",false});
    check(controller.snapshot().phase==ContentPhase::Downloaded);

    // Link-only FTB modpack exposes version links cleanly while blocking unverified direct store download
    core::ContentQuery ftbQ{"stone","1.18.2","forge",0,20,core::ContentProvider::Ftb,core::ContentKind::Modpack,core::ContentSort::Downloads};
    check(controller.search(ftbQ));
    core::ContentProject fp;
    fp.provider=core::ContentProvider::Ftb; fp.id="100"; fp.slug="ftb-stoneblock-3"; fp.title="FTB StoneBlock 3"; fp.kind=core::ContentKind::Modpack;
    source.searchDone(core::ContentPage{{fp},0,20,1});
    check(controller.selectProject("100"));
    core::ContentVersion fv; fv.id="100638"; fv.projectId="100"; fv.name="1.11.7"; fv.number="1.11.7"; fv.releaseType="release";
    fv.gameVersions={"1.18.2"}; fv.loaders={"forge"}; fv.provider=core::ContentProvider::Ftb;
    fv.downloadUrl="https://api.feed-the-beast.com/v1/modpacks/public/modpack/100/100638";
    fv.linkKind=core::DownloadLinkKind::ManifestApi;
    source.versionsDone(std::vector<core::ContentVersion>{fv});
    check(controller.snapshot().versions.size()==1);
    const int beforeCalls = files.calls;
    check(!controller.download("100638") && files.calls == beforeCalls);

    // CurseForge ApiKeyRequired error handling
    core::ContentQuery cfQ{"create","1.20.1","forge",0,20,core::ContentProvider::CurseForge,core::ContentKind::Mod,core::ContentSort::Downloads};
    check(controller.search(cfQ));
    source.searchDone(ContentError::ApiKeyRequired);
    check(controller.snapshot().phase==ContentPhase::Failed && controller.snapshot().error==ContentError::ApiKeyRequired);

    {
        ContentController temporary(source,files); check(temporary.search(q));
    }
    source.searchDone(page); // Destroyed controller cannot receive stale completion.
    std::cout<<"content controller scenarios passed\n";
}
