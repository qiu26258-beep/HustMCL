#include "market_http.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace hustmcl::services::detail {
using namespace application;

bool allowedMarketBase(const QUrl& base, const QUrl& canonicalBase, bool allowLoopbackHttp) {
    if (base == canonicalBase) return true;
    return allowLoopbackHttp && base.scheme() == QLatin1String("http") &&
           base.host() == QLatin1String("127.0.0.1") && base.userInfo().isEmpty() &&
           !base.hasQuery() && !base.hasFragment();
}

MarketHttpClient::MarketHttpClient(QObject* parent)
    : QObject(parent), network_(std::make_unique<QNetworkAccessManager>()) {}

MarketHttpClient::~MarketHttpClient() {
    for (const auto& [id, reply] : replies_) {
        Q_UNUSED(id);
        QObject::disconnect(reply, nullptr, this, nullptr);
    }
    network_.reset();
    replies_.clear();
}

void MarketHttpClient::get(const QString& operationId,
                           const QUrl& url,
                           int timeoutMs,
                           const QVector<QPair<QByteArray, QByteArray>>& extraHeaders,
                           bool mapAuthErrorToApiKey,
                           std::function<void(ContentResult<QByteArray>)> done) {
    if (timeoutMs <= 0 || operationId.isEmpty() || replies_.contains(operationId)) {
        done(ContentError::InvalidRequest);
        return;
    }
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "HustMCL/0.1 (https://github.com/qiu26258-beep/HustMCL)");
    request.setRawHeader("Accept", "application/json");
    for (const auto& header : extraHeaders) {
        request.setRawHeader(header.first, header.second);
    }
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);

    auto* reply = network_->get(request);
    replies_[operationId] = reply;
    auto body = std::make_shared<QByteArray>();
    auto error = std::make_shared<ContentError>(ContentError::None);
    auto* timer = new QTimer(reply);
    timer->setSingleShot(true);

    connect(timer, &QTimer::timeout, reply, [reply, error] {
        *error = ContentError::Timeout;
        reply->abort();
    });
    connect(reply, &QNetworkReply::readyRead, reply, [reply, body, error] {
        body->append(reply->readAll());
        if (body->size() > kMaxMarketBody) {
            *error = ContentError::InvalidResponse;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, operationId, body, error, timer, mapAuthErrorToApiKey, done = std::move(done)]() mutable {
                timer->stop();
                body->append(reply->readAll());
                replies_.erase(operationId);
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (reply->property("cancelled").toBool()) {
                    *error = ContentError::Cancelled;
                } else if (body->size() > kMaxMarketBody) {
                    *error = ContentError::InvalidResponse;
                } else if (*error == ContentError::None) {
                    if (status == 429) {
                        *error = ContentError::RateLimited;
                    } else if (mapAuthErrorToApiKey && (status == 401 || status == 403)) {
                        *error = ContentError::ApiKeyRequired;
                    } else if (status == 404) {
                        *error = ContentError::NotFound;
                    } else if (status >= 300 && status < 400) {
                        *error = ContentError::InvalidResponse;
                    } else if (status != 200 || reply->error() != QNetworkReply::NoError) {
                        *error = ContentError::Network;
                    }
                }
                reply->deleteLater();
                if (*error != ContentError::None) {
                    done(*error);
                } else {
                    done(std::move(*body));
                }
            });
    timer->start(timeoutMs);
}

void MarketHttpClient::cancel(const QString& operationId) {
    const auto it = replies_.find(operationId);
    if (it != replies_.end()) {
        it->second->setProperty("cancelled", true);
        it->second->abort();
    }
}

void MarketHttpClient::cancelPrefix(const QString& prefix) {
    if (prefix.isEmpty()) return;
    QVector<QNetworkReply*> toAbort;
    for (const auto& [id, reply] : replies_) {
        if (id == prefix || id.startsWith(prefix)) {
            toAbort.push_back(reply);
        }
    }
    for (auto* reply : toAbort) {
        reply->setProperty("cancelled", true);
        reply->abort();
    }
}

} // namespace hustmcl::services::detail
