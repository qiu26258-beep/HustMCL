#pragma once
#include <hustmcl/application/content_market.h>
#include <hustmcl/application/file_acquisition.h>
#include <QThreadPool>
#include <QUrl>
#include <atomic>
#include <memory>

namespace hustmcl::services {
class QtContentDownloadStore final : public QObject, public application::ContentDownloadStore {
public:
    struct Options {
        int timeoutMs = 30000;
        bool allowLoopbackHttp = false;
        QUrl hangarCdnOverride;
    };

    QtContentDownloadStore(QString dataRoot, application::FileAcquirer& acquirer, QObject* parent = nullptr);
    QtContentDownloadStore(QString dataRoot, application::FileAcquirer& acquirer, Options options, QObject* parent = nullptr);
    ~QtContentDownloadStore() override;

    void acquire(const QString& operationId, const application::ContentDownloadRequest& request,
                 std::function<void(application::ContentResult<application::ContentDownloadResult>)> done) override;
    void cancel(const QString& operationId) override;

private:
    QString root_, operation_;
    application::FileAcquirer& acquirer_;
    Options options_;
    QThreadPool workers_;
    std::shared_ptr<std::atomic_bool> cancelled_;
};
} // namespace hustmcl::services
