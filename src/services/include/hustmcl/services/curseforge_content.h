#pragma once
#include <hustmcl/application/content_market.h>
#include <QUrl>
#include <functional>
#include <memory>
#include <vector>

namespace hustmcl::services {
namespace detail {
class MarketHttpClient;
}

application::ContentResult<core::ContentPage> parseCurseForgeSearch(
    const QByteArray& bytes, core::ContentKind expectedKind);
application::ContentResult<std::vector<core::ContentVersion>> parseCurseForgeFiles(
    const QByteArray& bytes, const std::string& projectId, core::ContentKind kind,
    const std::string& projectPageUrl = {});
application::ContentResult<std::vector<core::PopularModpack>> parseCurseForgePopularModpacks(
    const QByteArray& bytes);

class CurseForgeContentSource final : public QObject, public application::ContentSource {
public:
    struct Options {
        QUrl base = QUrl("https://api.curseforge.com/v1/");
        QString apiKey;
        int timeoutMs = 15000;
        bool allowLoopbackHttp = false;
    };
    static QString apiKeyFromEnvironment();

    explicit CurseForgeContentSource(Options options, QObject* parent = nullptr);
    ~CurseForgeContentSource() override;

    bool hasApiKey() const { return !options_.apiKey.trimmed().isEmpty(); }
    void search(const QString& operationId, const core::ContentQuery& query,
                std::function<void(application::ContentResult<core::ContentPage>)> done) override;
    void versions(const QString& operationId, const std::string& projectId, const core::ContentQuery& query,
                  std::function<void(application::ContentResult<std::vector<core::ContentVersion>>)> done) override;
    void fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                              std::function<void(application::ContentResult<std::vector<core::PopularModpack>>)> done);
    void cancel(const QString& operationId) override;

private:
    void get(const QString& id, const QUrl& url, std::function<void(application::ContentResult<QByteArray>)> done);
    Options options_;
    std::unique_ptr<detail::MarketHttpClient> http_;
};

} // namespace hustmcl::services
