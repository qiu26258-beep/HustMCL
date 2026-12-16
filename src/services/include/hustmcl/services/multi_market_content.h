#pragma once
#include <hustmcl/application/content_market.h>
#include <hustmcl/application/popular_modpacks.h>
#include <QObject>
#include <map>
#include <memory>

namespace hustmcl::services {
class ModrinthContentSource;
class CurseForgeContentSource;
class HangarContentSource;
class FtbContentSource;
class TechnicContentSource;

class MultiMarketContentSource final : public QObject, public application::ContentSource {
public:
    struct Providers {
        application::ContentSource* modrinth = nullptr;
        application::ContentSource* curseForge = nullptr;
        application::ContentSource* hangar = nullptr;
        application::ContentSource* ftb = nullptr;
        application::ContentSource* technic = nullptr;
    };

    explicit MultiMarketContentSource(Providers providers, QObject* parent = nullptr);
    ~MultiMarketContentSource() override;

    void search(const QString& operationId, const core::ContentQuery& query,
                std::function<void(application::ContentResult<core::ContentPage>)> done) override;
    void versions(const QString& operationId, const std::string& projectId, const core::ContentQuery& query,
                  std::function<void(application::ContentResult<std::vector<core::ContentVersion>>)> done) override;
    void cancel(const QString& operationId) override;

private:
    application::ContentSource* sourceFor(core::ContentProvider provider) const;
    Providers providers_;
    std::map<QString, core::ContentProvider> active_;
};

class AggregatedPopularModpacksSource final : public QObject, public application::PopularModpacksSource {
public:
    struct Providers {
        ModrinthContentSource* modrinth = nullptr;
        FtbContentSource* ftb = nullptr;
        TechnicContentSource* technic = nullptr;
        CurseForgeContentSource* curseForge = nullptr;
    };

    explicit AggregatedPopularModpacksSource(Providers providers, QObject* parent = nullptr);
    ~AggregatedPopularModpacksSource() override;

    void fetch(const QString& operationId, const core::PopularModpacksQuery& query,
               std::function<void(application::ContentResult<application::PopularModpacksBatch>)> done) override;
    void cancel(const QString& operationId) override;

private:
    struct AggregateJob;
    Providers providers_;
    std::map<QString, std::shared_ptr<AggregateJob>> jobs_;
};

} // namespace hustmcl::services
