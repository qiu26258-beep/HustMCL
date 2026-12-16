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

struct TechnicListEntry {
    std::string slug;
    std::string name;
    std::string pageUrl;
};

struct TechnicPackDetail {
    core::ContentProject project;
    std::vector<core::ContentVersion> versions;
    std::optional<core::PopularModpack> popular;
};

application::ContentResult<std::vector<TechnicListEntry>> parseTechnicPackList(const QByteArray& bytes);
application::ContentResult<TechnicPackDetail> parseTechnicPackDetail(
    const QByteArray& bytes, const std::string& fallbackSlug = {});

class TechnicContentSource final : public QObject, public application::ContentSource {
public:
    struct Options {
        QUrl base = QUrl("https://api.technicpack.net/");
        int timeoutMs = 15000;
        bool allowLoopbackHttp = false;
    };
    explicit TechnicContentSource(Options options, QObject* parent = nullptr);
    ~TechnicContentSource() override;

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
    void fetchDetails(const QString& opId, std::vector<TechnicListEntry> entries,
                      std::function<void(application::ContentResult<std::vector<TechnicPackDetail>>)> done);
    Options options_;
    std::unique_ptr<detail::MarketHttpClient> http_;
    std::map<QString, std::shared_ptr<BatchJob>> jobs_;
};

} // namespace hustmcl::services
