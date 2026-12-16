#pragma once
#include <hustmcl/application/content_market.h>
#include <QUrl>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace hustmcl::services {
namespace detail {
class MarketHttpClient;
}

application::ContentResult<core::ContentPage> parseModrinthSearch(
    const QByteArray& bytes, core::ContentKind expectedKind = core::ContentKind::Mod);
application::ContentResult<std::vector<core::ContentVersion>> parseModrinthVersions(
    const QByteArray& bytes, const std::string& projectId, core::ContentKind kind = core::ContentKind::Mod);
application::ContentResult<std::vector<core::ContentVersion>> parseModrinthBatchVersions(
    const QByteArray& bytes, core::ContentKind kind = core::ContentKind::Modpack);

class ModrinthContentSource final : public QObject, public application::ContentSource {
public:
    struct Options {
        QUrl base = QUrl("https://api.modrinth.com/v2/");
        int timeoutMs = 15000;
        bool allowLoopbackHttp = false;
    };
    explicit ModrinthContentSource(Options options, QObject* parent = nullptr);
    ~ModrinthContentSource() override;

    void search(const QString& operationId, const core::ContentQuery& query,
                std::function<void(application::ContentResult<core::ContentPage>)> done) override;
    void versions(const QString& operationId, const std::string& projectId, const core::ContentQuery& query,
                  std::function<void(application::ContentResult<std::vector<core::ContentVersion>>)> done) override;
    void fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                              std::function<void(application::ContentResult<std::vector<core::PopularModpack>>)> done);
    void cancel(const QString& operationId) override;

private:
    struct PopularJob;
    void get(const QString& id, const QUrl& url, std::function<void(application::ContentResult<QByteArray>)> done);
    Options options_;
    std::unique_ptr<detail::MarketHttpClient> http_;
    std::map<QString, std::shared_ptr<PopularJob>> popularJobs_;
};

} // namespace hustmcl::services
