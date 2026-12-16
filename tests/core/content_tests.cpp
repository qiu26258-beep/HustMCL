#include <hustmcl/core/content.h>
#include <cstdlib>
#include <iostream>
using namespace hustmcl::core;
void check(bool ok) { if(!ok) std::abort(); }
int main() {
    // Existing Modrinth mod rules (backward-compatible aggregate init)
    ContentQuery q{"sodium","1.20.1","fabric",0,20};
    check(validContentQuery(q)); q.text="中文 &?"; check(validContentQuery(q));
    auto invalid=q; invalid.loader="../../forge"; check(!validContentQuery(invalid));
    invalid=q; invalid.offset=-1; check(!validContentQuery(invalid));
    invalid=q; invalid.limit=101; check(!validContentQuery(invalid));
    ContentFile file{"sodium.jar",{"https://cdn.modrinth.com/data/example.jar",std::string(40,'a'),12},true};
    check(validContentFile(file));
    for(const auto* name:{"../a.jar","a/b.jar","CON.jar","LPT1.jar","a.jar.","a.exe","a.jar:bad"}) { auto bad=file; bad.name=name; check(!validContentFile(bad)); }
    auto bad=file; bad.download.url="https://cdn.modrinth.com.evil.test/a"; check(!validContentFile(bad));
    bad=file; bad.download.sha1="bad"; check(!validContentFile(bad));
    ContentVersion v{"Version1","Project1","name","1","release",{"1.20.1"},{"fabric"},{file},{}};
    check(contentDownloadFile(v,q).has_value());
    auto mismatch=q; mismatch.loader="forge"; check(!contentDownloadFile(v,mismatch));
    mismatch=q; mismatch.gameVersion="26.2"; check(!contentDownloadFile(v,mismatch));
    v.files.push_back(file); check(!contentDownloadFile(v,q));
    v.files[0].primary=false; v.files[1].primary=false; check(!contentDownloadFile(v,q));
    v.files.pop_back(); check(contentDownloadFile(v,q).has_value());
    v.projectId="../bad"; check(!contentDownloadFile(v,q));

    // Multi-market provider & kind compatibility matrix
    check(contentProviderKey(ContentProvider::Modrinth) == "modrinth");
    check(contentProviderKey(ContentProvider::CurseForge) == "curseforge");
    check(contentProviderKey(ContentProvider::Hangar) == "hangar");
    check(contentProviderKey(ContentProvider::Ftb) == "ftb");
    check(contentProviderKey(ContentProvider::Technic) == "technic");
    check(providerSupportsKind(ContentProvider::Modrinth, ContentKind::Modpack));
    check(providerSupportsKind(ContentProvider::Modrinth, ContentKind::ResourcePack));
    check(providerSupportsKind(ContentProvider::Modrinth, ContentKind::Shader));
    check(!providerSupportsKind(ContentProvider::Modrinth, ContentKind::Plugin));
    check(providerSupportsKind(ContentProvider::CurseForge, ContentKind::Mod));
    check(providerSupportsKind(ContentProvider::CurseForge, ContentKind::Modpack));
    check(providerSupportsKind(ContentProvider::Hangar, ContentKind::Plugin));
    check(!providerSupportsKind(ContentProvider::Hangar, ContentKind::Modpack));
    check(providerSupportsKind(ContentProvider::Ftb, ContentKind::Modpack));
    check(!providerSupportsKind(ContentProvider::Ftb, ContentKind::Mod));
    check(providerSupportsKind(ContentProvider::Technic, ContentKind::Modpack));
    check(providerSupportsPopularModpacks(ContentProvider::Modrinth));
    check(providerSupportsPopularModpacks(ContentProvider::CurseForge));
    check(providerSupportsPopularModpacks(ContentProvider::Ftb));
    check(providerSupportsPopularModpacks(ContentProvider::Technic));
    check(!providerSupportsPopularModpacks(ContentProvider::Hangar));

    // Provider-specific ID validation
    check(validContentId(ContentProvider::CurseForge, "394468"));
    check(!validContentId(ContentProvider::CurseForge, "0"));
    check(!validContentId(ContentProvider::CurseForge, "abc123"));
    check(validContentId(ContentProvider::Ftb, "100"));
    check(!validContentId(ContentProvider::Ftb, "-5"));
    check(validContentId(ContentProvider::Hangar, "ViaBackwards"));
    check(!validContentId(ContentProvider::Hangar, "../escape"));
    check(!validContentId(ContentProvider::Hangar, "CON"));
    check(validContentId(ContentProvider::Technic, "shivaxi-rlcraft"));
    check(!validContentId(ContentProvider::Technic, "bad/slug"));

    // Multi-market query validation
    ContentQuery cfPack{"", "1.21.1", "neoforge", 0, 20, ContentProvider::CurseForge, ContentKind::Modpack, ContentSort::Downloads};
    check(validContentQuery(cfPack));
    ContentQuery hangarPlugin{"via", "1.21.1", "paper", 0, 20, ContentProvider::Hangar, ContentKind::Plugin, ContentSort::Downloads};
    check(validContentQuery(hangarPlugin));
    auto badHangar = hangarPlugin; badHangar.loader = "fabric"; check(!validContentQuery(badHangar));
    auto badFtb = cfPack; badFtb.provider = ContentProvider::Ftb; badFtb.kind = ContentKind::Mod; check(!validContentQuery(badFtb));
    ContentQuery shaderQ{"complementary", "1.21.1", "", 0, 20, ContentProvider::Modrinth, ContentKind::Shader, ContentSort::Downloads};
    check(validContentQuery(shaderQ));
    shaderQ.loader = "fabric"; check(!validContentQuery(shaderQ));

    // Multi-market file & hash validation
    ContentFile mrpack{"pack.mrpack", {"https://cdn.modrinth.com/data/1KVo5zza/pack.mrpack", std::string(40, 'b'), 4096}, true};
    check(validContentFile(mrpack, ContentProvider::Modrinth, ContentKind::Modpack));
    check(!validContentFile(mrpack, ContentProvider::Modrinth, ContentKind::Mod));

    ContentFile cfZip{"rlcraft.zip", {"https://edge.forgecdn.net/files/1234/567/rlcraft.zip", std::string(40, 'c'), 8192}, true};
    check(validContentFile(cfZip, ContentProvider::CurseForge, ContentKind::Modpack));
    auto badCfHost = cfZip; badCfHost.download.url = "https://cdn.modrinth.com/rlcraft.zip";
    check(!validContentFile(badCfHost, ContentProvider::CurseForge, ContentKind::Modpack));

    ContentFile hangarJar{"ViaBackwards-5.13.0.jar", {"https://hangarcdn.papermc.io/plugins/ViaVersion/ViaBackwards/5.13.0.jar", "", 1440114}, true, std::string(64, 'd')};
    check(validContentFile(hangarJar, ContentProvider::Hangar, ContentKind::Plugin));
    auto badHangarHash = hangarJar; badHangarHash.sha256 = "short";
    check(!validContentFile(badHangarHash, ContentProvider::Hangar, ContentKind::Plugin));
    ContentVersion hangarVer{"35974", "ViaBackwards", "5.13.0", "5.13.0", "release", {"1.21.1"}, {"paper"}, {hangarJar}, {}, ContentProvider::Hangar};
    check(contentDownloadFile(hangarVer, hangarPlugin).has_value());

    // External URL safety rules
    check(validSafeExternalUrl("https://cdn.modrinth.com/data/a.mrpack"));
    check(!validSafeExternalUrl("http://apocgaming.net/mp/pack.zip", false));
    check(validSafeExternalUrl("http://apocgaming.net/mp/pack.zip", true));
    check(!validSafeExternalUrl("javascript:alert(1)", true));
    check(!validSafeExternalUrl("file:///C:/Windows/win.ini", true));
    check(!validSafeExternalUrl("https://user@evil.example/a.zip", true));
    check(!validSafeExternalUrl("https://localhost/a.zip", true));

    // Popular modpacks rules, validation, deduplication, and ranking
    PopularModpacksQuery popQ;
    check(validPopularModpacksQuery(popQ));
    PopularModpacksQuery badPopQ = popQ; badPopQ.provider = ContentProvider::Hangar;
    check(!validPopularModpacksQuery(badPopQ));

    PopularModpack mrPopular{
        ContentProvider::Modrinth, "1KVo5zza", "fabulously-optimized", "Fabulously Optimized",
        "Speedy optimization pack", 20000000, "ThPPp2Yh", "16.0.0",
        {"1.21.1"}, {"fabric"},
        "https://cdn.modrinth.com/data/1KVo5zza/versions/ThPPp2Yh/FO.mrpack",
        DownloadLinkKind::DirectArchive, "FO.mrpack", std::string(40, 'e'), 172870,
        "https://modrinth.com/modpack/fabulously-optimized", true, true
    };
    check(validPopularModpack(mrPopular));
    check(toPopularModpackContentFile(mrPopular).has_value());

    PopularModpack ftbPopular{
        ContentProvider::Ftb, "100", "ftb-stoneblock-3", "FTB StoneBlock 3",
        "Subterranean kingdom", 2534469, "100638", "1.11.7",
        {"1.18.2"}, {"forge"},
        "https://api.feed-the-beast.com/v1/modpacks/public/modpack/100/100638",
        DownloadLinkKind::ManifestApi, "", "", 0,
        "https://www.feed-the-beast.com/modpacks/100-ftb-stoneblock-3", false, false
    };
    check(validPopularModpack(ftbPopular));
    check(!toPopularModpackContentFile(ftbPopular).has_value());

    PopularModpack technicPopular{
        ContentProvider::Technic, "shivaxi-rlcraft", "shivaxi-rlcraft", "RLCraft",
        "Hardcore modpack", 1109459, "2.9.3", "2.9.3",
        {"1.12.2"}, {"forge"},
        "http://apocgaming.net/mp/rlcraft.zip",
        DownloadLinkKind::DirectArchive, "", "", 0,
        "https://www.technicpack.net/modpack/shivaxi-rlcraft", false, false
    };
    check(validPopularModpack(technicPopular));

    // Reject forged importSupported on non-Modrinth or missing hash on directDownloadSupported
    auto forgedImport = ftbPopular; forgedImport.importSupported = true;
    check(!validPopularModpack(forgedImport));
    auto badDirect = mrPopular; badDirect.sha1 = "invalid";
    check(!validPopularModpack(badDirect));

    // Ranking & deduplication preserves distinct providers even with same title/id pattern
    auto mrDup = mrPopular; mrDup.downloads = 1;
    const auto ranked = rankPopularModpacks({technicPopular, ftbPopular, mrPopular, mrDup, badDirect}, popQ);
    check(ranked.size() == 3);
    check(ranked[0].provider == ContentProvider::Modrinth && ranked[0].id == "1KVo5zza");
    check(ranked[1].provider == ContentProvider::Ftb && ranked[1].id == "100");
    check(ranked[2].provider == ContentProvider::Technic && ranked[2].id == "shivaxi-rlcraft");

    PopularModpacksQuery fabricOnly{std::nullopt, "1.21.1", "fabric", 8};
    const auto filtered = rankPopularModpacks(ranked, fabricOnly);
    check(filtered.size() == 1 && filtered[0].id == "1KVo5zza");

    std::cout<<"content rules passed\n";
}
