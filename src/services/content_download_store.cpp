#include <hustmcl/services/content_download_store.h>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QTemporaryFile>
#include <QTimer>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace hustmcl::services {
using namespace application;
namespace {
bool safe(QString path) {
    path = QDir::cleanPath(path);
    if (!QDir::isAbsolutePath(path)) return false;
    for (;;) {
        const auto native = QDir::toNativeSeparators(path);
        const auto attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        const auto parent = QFileInfo(path).absolutePath();
        if (parent == path) return true;
        path = parent;
    }
}

ContentError verifyDigest(const QString& path, std::uint64_t expectedSize,
                          QCryptographicHash::Algorithm algorithm, const std::string& expectedHex,
                          const std::atomic_bool& cancelled) {
    if (!safe(path) || !QFileInfo(path).isFile()) return ContentError::Storage;
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return ContentError::Storage;
    if (input.size() != static_cast<qint64>(expectedSize)) return ContentError::Integrity;
    QCryptographicHash hash(algorithm);
    while (!input.atEnd()) {
        if (cancelled) return ContentError::Cancelled;
        const auto bytes = input.read(65536);
        if (bytes.isEmpty() && input.error() != QFile::NoError) return ContentError::Storage;
        hash.addData(bytes);
    }
    return hash.result().toHex().toStdString() == expectedHex ? ContentError::None : ContentError::Integrity;
}

ContentResult<QString> prepareDestinationDir(const QString& root, const ContentDownloadRequest& request) {
    if (!safe(root)) return ContentError::Storage;
    QString directory = root;
    const auto providerKey = QString::fromStdString(core::contentProviderKey(request.provider));
    for (const auto& part : {QStringLiteral("content-downloads"), providerKey,
                             QString::fromStdString(request.projectId), QString::fromStdString(request.versionId)}) {
        const auto next = QDir(directory).filePath(part);
        if (!QFileInfo::exists(next) && !QDir(directory).mkdir(part)) return ContentError::Storage;
        if (!safe(next) || !QFileInfo(next).isDir()) return ContentError::Storage;
        directory = next;
    }
    return directory;
}

ContentResult<ContentDownloadResult> publishSha1(const QString& root, const QString& cache,
                                                 const ContentDownloadRequest& request,
                                                 const std::atomic_bool& cancelled) {
    const auto verified = verifyDigest(cache, request.file.download.size, QCryptographicHash::Sha1,
                                       request.file.download.sha1, cancelled);
    if (verified != ContentError::None) return verified;
    const auto dirRes = prepareDestinationDir(root, request);
    if (const auto* err = std::get_if<ContentError>(&dirRes)) return *err;
    const auto directory = std::get<QString>(dirRes);

    const auto lockPath = QDir(root).filePath(QStringLiteral("content-downloads/.publish.lock"));
    if (QFileInfo::exists(lockPath) && !safe(lockPath)) return ContentError::Storage;
    QLockFile lock(lockPath);
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) return ContentError::Conflict;

    const auto target = QDir(directory).filePath(QString::fromStdString(request.file.name));
    if (QFileInfo::exists(target)) {
        const auto current = verifyDigest(target, request.file.download.size, QCryptographicHash::Sha1,
                                          request.file.download.sha1, cancelled);
        if (current == ContentError::Cancelled) return current;
        if (current != ContentError::None) return ContentError::Conflict;
        return ContentDownloadResult{target, true};
    }

    QTemporaryFile staging(QDir(directory).filePath(QStringLiteral(".hustmcl-XXXXXX.part")));
    QFile input(cache);
    if (!staging.open() || !input.open(QIODevice::ReadOnly)) return ContentError::Storage;
    QCryptographicHash hash(QCryptographicHash::Sha1);
    qint64 size = 0;
    while (!input.atEnd()) {
        if (cancelled) return ContentError::Cancelled;
        const auto bytes = input.read(65536);
        if (bytes.isEmpty() && input.error() != QFile::NoError) return ContentError::Storage;
        size += bytes.size();
        hash.addData(bytes);
        if (size > static_cast<qint64>(request.file.download.size) || staging.write(bytes) != bytes.size()) {
            return ContentError::Storage;
        }
    }
    if (size != static_cast<qint64>(request.file.download.size) ||
        hash.result().toHex().toStdString() != request.file.download.sha1) {
        return ContentError::Integrity;
    }
    if (cancelled) return ContentError::Cancelled;
    if (!staging.flush() || !safe(directory)) return ContentError::Storage;
    staging.close();
    if (!staging.rename(target)) return ContentError::Conflict;
    staging.setAutoRemove(false);
    return ContentDownloadResult{target, false};
}

ContentResult<ContentDownloadResult> downloadAndPublishSha256(const QString& root,
                                                              const ContentDownloadRequest& request,
                                                              const QtContentDownloadStore::Options& options,
                                                              const std::atomic_bool& cancelled) {
    if (options.timeoutMs <= 0) return ContentError::InvalidRequest;
    const auto dirRes = prepareDestinationDir(root, request);
    if (const auto* err = std::get_if<ContentError>(&dirRes)) return *err;
    const auto directory = std::get<QString>(dirRes);

    const auto lockPath = QDir(root).filePath(QStringLiteral("content-downloads/.publish.lock"));
    if (QFileInfo::exists(lockPath) && !safe(lockPath)) return ContentError::Storage;
    QLockFile lock(lockPath);
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) return ContentError::Conflict;

    const auto target = QDir(directory).filePath(QString::fromStdString(request.file.name));
    if (QFileInfo::exists(target)) {
        const auto current = verifyDigest(target, request.file.download.size, QCryptographicHash::Sha256,
                                          request.file.sha256, cancelled);
        if (current == ContentError::Cancelled) return current;
        if (current != ContentError::None) return ContentError::Conflict;
        return ContentDownloadResult{target, true};
    }

    QUrl url(QString::fromStdString(request.file.download.url), QUrl::StrictMode);
    if (options.allowLoopbackHttp && options.hangarCdnOverride.isValid() &&
        options.hangarCdnOverride.scheme() == QLatin1String("http") &&
        options.hangarCdnOverride.host() == QLatin1String("127.0.0.1") &&
        request.file.download.url.starts_with("https://hangarcdn.papermc.io/")) {
        const auto suffix = QString::fromStdString(request.file.download.url.substr(std::string("https://hangarcdn.papermc.io/").size()));
        url = options.hangarCdnOverride.resolved(QUrl(suffix));
    }

    QTemporaryFile staging(QDir(directory).filePath(QStringLiteral(".hustmcl-XXXXXX.part")));
    if (!staging.open()) return ContentError::Storage;

    QNetworkAccessManager network;
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "HustMCL/0.1 (https://github.com/qiu26258-beep/HustMCL)");
    req.setRawHeader("Accept-Encoding", "identity");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    std::unique_ptr<QNetworkReply> ownedReply(network.get(req));
    auto* reply = ownedReply.get();
    reply->setReadBufferSize(65536);

    QEventLoop loop;
    QTimer deadline, poll;
    deadline.setSingleShot(true);
    ContentError error = ContentError::None;
    QCryptographicHash digest(QCryptographicHash::Sha256);
    std::uint64_t received = 0;

    auto drain = [&] {
        while (reply->bytesAvailable() && error == ContentError::None) {
            const auto bytes = reply->read(65536);
            if (bytes.isEmpty()) break;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status != 0 && status != 200) { reply->abort(); break; }
            const auto size = static_cast<std::uint64_t>(bytes.size());
            if (size > request.file.download.size - received) {
                error = ContentError::Integrity;
                reply->abort();
                break;
            }
            if (staging.write(bytes) != bytes.size()) {
                error = ContentError::Storage;
                reply->abort();
                break;
            }
            digest.addData(bytes);
            received += size;
        }
    };

    QObject::connect(reply, &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&deadline, &QTimer::timeout, &loop, [&] { error = ContentError::Timeout; reply->abort(); });
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (cancelled) { error = ContentError::Cancelled; reply->abort(); } });
    deadline.start(options.timeoutMs);
    poll.start(10);
    loop.exec();
    drain();

    if (cancelled) return ContentError::Cancelled;
    if (error != ContentError::None) return error;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 429) return ContentError::RateLimited;
    if (status == 404) return ContentError::NotFound;
    if (status >= 300 && status < 400) return ContentError::InvalidResponse;
    if (reply->error() != QNetworkReply::NoError || status != 200) return ContentError::Network;
    if (received != request.file.download.size || digest.result().toHex().toStdString() != request.file.sha256) {
        return ContentError::Integrity;
    }
    if (!staging.flush() || !safe(directory)) return ContentError::Storage;
    staging.close();
    if (cancelled) return ContentError::Cancelled;
    if (!staging.rename(target)) return ContentError::Conflict;
    staging.setAutoRemove(false);
    return ContentDownloadResult{target, false};
}

ContentError fileError(FileError error) {
    switch (error) {
    case FileError::Cancelled: return ContentError::Cancelled;
    case FileError::Integrity: return ContentError::Integrity;
    case FileError::Network: return ContentError::Network;
    case FileError::Timeout: return ContentError::Timeout;
    case FileError::Locked:
    case FileError::Busy: return ContentError::Conflict;
    default: return ContentError::Storage;
    }
}
} // namespace

QtContentDownloadStore::QtContentDownloadStore(QString root, FileAcquirer& acquirer, QObject* parent)
    : QtContentDownloadStore(std::move(root), acquirer, Options{}, parent) {}

QtContentDownloadStore::QtContentDownloadStore(QString root, FileAcquirer& acquirer, Options options, QObject* parent)
    : QObject(parent), root_(std::move(root)), acquirer_(acquirer), options_(std::move(options)) {
    workers_.setMaxThreadCount(1);
}

QtContentDownloadStore::~QtContentDownloadStore() {
    const auto id = operation_;
    operation_.clear();
    if (cancelled_) *cancelled_ = true;
    acquirer_.cancel(id);
    workers_.waitForDone();
}

void QtContentDownloadStore::acquire(const QString& id, const ContentDownloadRequest& request,
                                     std::function<void(ContentResult<ContentDownloadResult>)> done) {
    if (!operation_.isEmpty()) { done(ContentError::Conflict); return; }
    if (id.isEmpty() || !core::validContentId(request.provider, request.projectId) ||
        !core::validContentId(request.provider, request.versionId) ||
        !core::validContentFile(request.file, request.provider, request.kind)) {
        done(ContentError::InvalidRequest);
        return;
    }
    operation_ = id;
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    const QPointer<QtContentDownloadStore> guard(this);

    if (request.provider == core::ContentProvider::Hangar) {
        const auto root = root_;
        const auto options = options_;
        const auto cancelled = cancelled_;
        workers_.start([guard, id, root, request, options, cancelled, done = std::move(done)]() mutable {
            auto output = downloadAndPublishSha256(root, request, options, *cancelled);
            if (guard) {
                QMetaObject::invokeMethod(guard.data(), [guard, id, output = std::move(output), done = std::move(done)]() mutable {
                    if (!guard || guard->operation_ != id) return;
                    guard->operation_.clear();
                    guard->cancelled_.reset();
                    done(std::move(output));
                }, Qt::QueuedConnection);
            }
        });
        return;
    }

    acquirer_.acquire(id, root_, request.file.download, [guard, id, request, done = std::move(done)](FileResult result) mutable {
        if (!guard || guard->operation_ != id) return;
        if (result.error != FileError::None) {
            guard->operation_.clear();
            guard->cancelled_.reset();
            done(fileError(result.error));
            return;
        }
        const auto root = guard->root_;
        const auto cancelled = guard->cancelled_;
        guard->workers_.start([guard, id, root, request, result, cancelled, done = std::move(done)]() mutable {
            auto output = publishSha1(root, result.cachePath, request, *cancelled);
            if (guard) {
                QMetaObject::invokeMethod(guard.data(), [guard, id, output = std::move(output), done = std::move(done)]() mutable {
                    if (!guard || guard->operation_ != id) return;
                    guard->operation_.clear();
                    guard->cancelled_.reset();
                    done(std::move(output));
                }, Qt::QueuedConnection);
            }
        });
    });
}

void QtContentDownloadStore::cancel(const QString& id) {
    if (id == operation_ && cancelled_) {
        *cancelled_ = true;
        acquirer_.cancel(id);
    }
}

} // namespace hustmcl::services
