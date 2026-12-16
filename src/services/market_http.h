#pragma once
#include <hustmcl/application/content_market.h>
#include <QByteArray>
#include <QObject>
#include <QPair>
#include <QUrl>
#include <QVector>
#include <functional>
#include <map>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace hustmcl::services::detail {

inline constexpr qsizetype kMaxMarketBody = 4 * 1024 * 1024;

bool allowedMarketBase(const QUrl& base, const QUrl& canonicalBase, bool allowLoopbackHttp);

class MarketHttpClient final : public QObject {
    Q_OBJECT
public:
    explicit MarketHttpClient(QObject* parent = nullptr);
    ~MarketHttpClient() override;

    void get(const QString& operationId,
             const QUrl& url,
             int timeoutMs,
             const QVector<QPair<QByteArray, QByteArray>>& extraHeaders,
             bool mapAuthErrorToApiKey,
             std::function<void(application::ContentResult<QByteArray>)> done);
    void cancel(const QString& operationId);
    void cancelPrefix(const QString& prefix);

private:
    std::unique_ptr<QNetworkAccessManager> network_;
    std::map<QString, QNetworkReply*> replies_;
};

} // namespace hustmcl::services::detail
