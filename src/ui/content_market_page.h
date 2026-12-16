#pragma once

#include "hustmcl/application/content_market.h"
#include "hustmcl/application/popular_modpacks.h"
#include "page_scaffold.h"

#include <QPointer>
#include <QString>

class QBoxLayout;
class QComboBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace hustmcl::ui {

class PrimaryActionBar;

// Multi-market content browser and popular modpack discovery page.
// Renders ContentSnapshot and PopularModpacksSnapshot and forwards explicit
// user intents to application controllers; never performs network, file, or
// compatibility work itself.
class ContentMarketPage : public PageScaffold {
    Q_OBJECT

public:
    enum class ViewMode {
        Search = 0,
        PopularModpacks = 1,
    };

    explicit ContentMarketPage(application::ContentController* controller = nullptr,
                               QWidget* parent = nullptr);

    void setController(application::ContentController* controller);
    application::ContentController* controller() const;
    void setPopularModpacksController(application::PopularModpacksController* controller);
    application::PopularModpacksController* popularModpacksController() const;
    void setModpackImportAvailable(bool available);
    void setViewMode(ViewMode mode);
    ViewMode viewMode() const;
    void triggerPopularAutoLoadIfIdle();

    void setSnapshot(const application::ContentSnapshot& snapshot);
    void setPopularSnapshot(const application::PopularModpacksSnapshot& snapshot);
    void focusPrimaryAction();

signals:
    // Emitted only when the application snapshot says the download completed.
    // MainWindow owns opening the folder and checking that it still exists.
    void openDownloadFolderRequested(const QString& filePath);
    // Emitted when the user requests opening a verified external link in a browser.
    void openExternalUrlRequested(const QString& url);
    // Emitted when the user requests importing a downloaded .mrpack file.
    void importDownloadedModpackRequested(const QString& filePath);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateResponsiveLayout();
    void updateSearchLayout();
    void updatePopularLayout();
    void updateModeSwitcher();
    void syncKindsForProvider(core::ContentProvider provider, core::ContentKind preferredKind);
    void syncLoadersForKind(core::ContentKind kind, const QString& preferredLoader);

    void updateSearchState();
    void updateResults();
    void updateProject();
    void updateVersions();
    void updateDependency();
    void updateVersionLinkBox();
    void updatePopularState();
    void updatePopularResults();
    void updatePopularDetail();
    void updateActionBar();

    void submitSearch(int offset);
    void submitPopularRefresh();
    const core::ContentVersion* selectedVersion() const;
    QString appliedFilterText() const;
    QString errorText(application::ContentError error, core::ContentProvider provider) const;
    QString errorCode(application::ContentError error) const;
    void copyToClipboard(const QString& text, QPushButton* feedbackButton, const QString& defaultLabel);
    void handlePrimary();
    void handleSecondary();

    QPointer<application::ContentController> m_controller;
    QPointer<application::PopularModpacksController> m_popularController;
    application::ContentSnapshot m_snapshot;
    application::PopularModpacksSnapshot m_popularSnapshot;
    ViewMode m_viewMode = ViewMode::Search;
    bool m_modpackImportAvailable = false;
    QString m_selectedVersionId;
    QString m_lastProjectId;
    bool m_initialized = false;
    bool m_popularInitialized = false;

    QWidget* m_content = nullptr;
    QWidget* m_modeBar = nullptr;
    QPushButton* m_tabSearch = nullptr;
    QPushButton* m_tabPopular = nullptr;
    QLabel* m_modeHint = nullptr;
    QStackedWidget* m_modeStack = nullptr;

    // Multi-market search view widgets
    QWidget* m_searchPage = nullptr;
    QBoxLayout* m_body = nullptr;
    QGridLayout* m_filterGrid = nullptr;
    QGridLayout* m_searchGrid = nullptr;
    QWidget* m_resultsPane = nullptr;
    QWidget* m_detailPane = nullptr;
    QFrame* m_bodyDivider = nullptr;
    QComboBox* m_provider = nullptr;
    QComboBox* m_kind = nullptr;
    QComboBox* m_sort = nullptr;
    QLineEdit* m_searchText = nullptr;
    QLineEdit* m_gameVersion = nullptr;
    QComboBox* m_loader = nullptr;
    QPushButton* m_searchButton = nullptr;
    QLabel* m_resultsSummary = nullptr;
    QListWidget* m_results = nullptr;
    QPushButton* m_previousPage = nullptr;
    QPushButton* m_nextPage = nullptr;
    QLabel* m_pageLabel = nullptr;
    QLabel* m_projectTitle = nullptr;
    QLabel* m_projectDescription = nullptr;
    QLabel* m_projectMeta = nullptr;
    QLabel* m_filterLabel = nullptr;
    QPushButton* m_openProjectPage = nullptr;
    QLabel* m_versionsTitle = nullptr;
    QListWidget* m_versions = nullptr;
    QLabel* m_dependency = nullptr;
    QFrame* m_versionLinkBox = nullptr;
    QLabel* m_versionLinkBadge = nullptr;
    QLineEdit* m_versionDownloadLink = nullptr;
    QPushButton* m_versionCopyLink = nullptr;
    QPushButton* m_versionOpenLink = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_importDownloaded = nullptr;
    QFrame* m_errorNotice = nullptr;
    QLabel* m_errorLabel = nullptr;
    QLabel* m_note = nullptr;

    // Popular modpacks view widgets
    QWidget* m_popularPage = nullptr;
    QGridLayout* m_popularFilterGrid = nullptr;
    QComboBox* m_popularProvider = nullptr;
    QLineEdit* m_popularGameVersion = nullptr;
    QComboBox* m_popularLoader = nullptr;
    QPushButton* m_popularRefresh = nullptr;
    QLabel* m_popularStatusStrip = nullptr;
    QBoxLayout* m_popularBody = nullptr;
    QWidget* m_popularResultsPane = nullptr;
    QFrame* m_popularBodyDivider = nullptr;
    QWidget* m_popularDetailPane = nullptr;
    QLabel* m_popularSummary = nullptr;
    QListWidget* m_popularResults = nullptr;
    QLabel* m_popularTitle = nullptr;
    QLabel* m_popularDescription = nullptr;
    QLabel* m_popularMeta = nullptr;
    QFrame* m_popularLinkBox = nullptr;
    QLabel* m_popularLinkBadge = nullptr;
    QLineEdit* m_popularDownloadUrl = nullptr;
    QPushButton* m_popularCopyLink = nullptr;
    QPushButton* m_popularOpenLink = nullptr;
    QPushButton* m_popularOpenPage = nullptr;
    QLabel* m_popularStatus = nullptr;
    QPushButton* m_popularImportPack = nullptr;
    QFrame* m_popularErrorNotice = nullptr;
    QLabel* m_popularErrorLabel = nullptr;
    QLabel* m_popularNote = nullptr;

    PrimaryActionBar* m_actionBar = nullptr;
};

} // namespace hustmcl::ui
