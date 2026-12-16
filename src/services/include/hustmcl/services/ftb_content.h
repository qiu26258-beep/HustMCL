#pragma once
#include <hustmcl/application/content_market.h>
#include <QUrl>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace hustmcl::services {
namespace detail {
class MarketHttpClient;
}

struct FtbPackDetail {
    core::ContentProject project;
    std::vector<core::ContentVersion> versions;
    std::optional<core::PopularModpack> popular;
};

application::ContentResult<std::vector<std::string>> parseFtbPackIdList(const QByteArray& bytes);
application::ContentResult<FtbPackDetail> parseFtbPackDetail(const QByteArray& bytes);

class FtbContentSource final : public QObject, public application::ContentSource {
public:
    struct Options {
        QUrl base = QUrl("https://api.feed-the-beast.com/v1/modpacks/");
        int timeoutMs = 15000;
        bool allowLoopbackHttp = false;
    };
    explicit FtbContentSource(Options options, QObject* parent = nullptr);
    ~FtbContentSource() override;

    void search(const QString& operationId, const core::ContentQuery& query,
                std::function<void(application::ContentResult<core::ContentPage>)> done) override;
    void versions(const QString& operationId, const std::string& projectId, const core::ContentQuery& query,
                  std::function<void(application::ContentResult<std::vector<core::ContentVersion>>)> done) override;
    void fetchPopularModpacks(const QString& operationId, const core::PopularModpacksQuery& query,
                              std::function<void(application::ContentResult<std::vector<core::PopularModpack>>)> done);
    void cancel(const QString& operationId) override;

private:
    struct BatchJob;
    void get(const QString& id, const QUrl& url, std::function<void(application::ContentResult<QByteArray>)> done);
    void fetchDetails(const QString& opId, std::vector<std::string> ids,
                      std::function<void(application::ContentResult<std::vector<FtbPackDetail>>)> done);
    Options options_;
    std::unique_ptr<detail::MarketHttpClient> http_;
    std::map<QString, std::shared_ptr<BatchJob>> jobs_;
};

} // namespace hustmcl::services
