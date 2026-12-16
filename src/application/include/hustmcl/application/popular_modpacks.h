#pragma once
#include <hustmcl/application/content_market.h>
#include <QObject>
#include <QString>
#include <functional>
#include <optional>
#include <vector>

namespace hustmcl::application {

struct ProviderFetchStatus {
    core::ContentProvider provider = core::ContentProvider::Modrinth;
    ContentError error = ContentError::None;
    int count = 0;
};

struct PopularModpacksBatch {
    std::vector<core::PopularModpack> packs;
    std::vector<ProviderFetchStatus> statuses;
};

class PopularModpacksSource {
public:
    virtual ~PopularModpacksSource() = default;
    // All completions run on the owning Qt event thread. Cancellation must settle callbacks.
    virtual void fetch(const QString& operationId, const core::PopularModpacksQuery& query,
                       std::function<void(ContentResult<PopularModpacksBatch>)> done) = 0;
    virtual void cancel(const QString& operationId) = 0;
};

enum class PopularModpacksPhase { Idle, Loading, Ready, Downloading, Cancelling, Downloaded, Cancelled, Failed };

struct PopularModpacksSnapshot {
    QString taskId;
    PopularModpacksPhase phase = PopularModpacksPhase::Idle;
    core::PopularModpacksQuery query;
    std::vector<core::PopularModpack> packs;
    std::vector<ProviderFetchStatus> statuses;
    std::optional<core::PopularModpack> selectedPack;
    QString downloadPath;
    bool reused = false;
    ContentError error = ContentError::None;
};

class PopularModpacksController final : public QObject {
    Q_OBJECT
public:
    PopularModpacksController(PopularModpacksSource& source, ContentDownloadStore& files, QObject* parent = nullptr);
    ~PopularModpacksController() override;

    PopularModpacksSnapshot snapshot() const { return state_; }
    bool refresh(const core::PopularModpacksQuery& query = {});
    bool selectPack(core::ContentProvider provider, const QString& packId);
    bool downloadSelected();
    bool cancel(const QString& taskId);

signals:
    void changed(const hustmcl::application::PopularModpacksSnapshot& snapshot);

private:
    bool fileBusy() const;
    QString begin(PopularModpacksPhase phase);
    void fail(ContentError error);

    PopularModpacksSource& source_;
    ContentDownloadStore& files_;
    PopularModpacksSnapshot state_;
};

} // namespace hustmcl::application

Q_DECLARE_METATYPE(hustmcl::application::PopularModpacksSnapshot)
