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

application::ContentResult<core::ContentPage> parseHangarSearch(const QByteArray& bytes);
application::ContentResult<std::vector<core::ContentVersion>> parseHangarVersions(
    const QByteArray& bytes, const std::string& projectId, const std::string& preferredLoader = {},
    const std::string& gameVersion = {});

class HangarContentSource final : public QObject, public application::ContentSource {
public:
    struct Options {
        QUrl base = QUrl("https://hangar.papermc.io/api/v1/");
        int timeoutMs = 15000;
        bool allowLoopbackHttp = false;
    };
    explicit HangarContentSource(Options options, QObject* parent = nullptr);
    ~HangarContentSource() override;

    void search(const QString& operationId, const core::ContentQuery& query,
                std::function<void(application::ContentResult<core::ContentPage>)> done) override;
    void versions(const QString& operationId, const std::string& projectId, const core::ContentQuery& query,
                  std::function<void(application::ContentResult<std::vector<core::ContentVersion>>)> done) override;
    void cancel(const QString& operationId) override;

private:
    using Versions = std::vector<core::ContentVersion>;
    void versionPage(const QString& id, const std::string& projectId, const core::ContentQuery& q,
                     int offset, Versions versions, std::function<void(application::ContentResult<Versions>)> done);
    void get(const QString& id, const QUrl& url, std::function<void(application::ContentResult<QByteArray>)> done);
    Options options_;
    std::unique_ptr<detail::MarketHttpClient> http_;
};

} // namespace hustmcl::services
