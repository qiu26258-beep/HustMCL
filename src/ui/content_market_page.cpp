#include "content_market_page.h"

#include "combo_box.h"
#include "copy.h"
#include "page_header.h"
#include "primary_action_bar.h"

#include <QBoxLayout>
#include <QClipboard>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLocale>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStringList>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace hustmcl::ui {

namespace {

QString textFromStd(const std::string& value)
{
    return QString::fromStdString(value);
}

QString providerDisplayName(core::ContentProvider provider)
{
    switch (provider) {
    case core::ContentProvider::Modrinth:
        return QStringLiteral("Modrinth");
    case core::ContentProvider::CurseForge:
        return QStringLiteral("CurseForge");
    case core::ContentProvider::Hangar:
        return QStringLiteral("Hangar");
    case core::ContentProvider::Ftb:
        return QStringLiteral("FTB");
    case core::ContentProvider::Technic:
        return QStringLiteral("Technic");
    }
    return QStringLiteral("Modrinth");
}

QString kindDisplayName(core::ContentKind kind)
{
    switch (kind) {
    case core::ContentKind::Mod:
        return QStringLiteral("模组");
    case core::ContentKind::Modpack:
        return QStringLiteral("整合包");
    case core::ContentKind::Plugin:
        return QStringLiteral("服务器插件");
    case core::ContentKind::ResourcePack:
        return QStringLiteral("资源包");
    case core::ContentKind::Shader:
        return QStringLiteral("光影包");
    }
    return QStringLiteral("模组");
}

QString linkKindDisplayName(core::DownloadLinkKind kind, const std::string& fileName)
{
    switch (kind) {
    case core::DownloadLinkKind::DirectArchive:
        if (QString::fromStdString(fileName).endsWith(QStringLiteral(".mrpack"), Qt::CaseInsensitive)) {
            return QStringLiteral("直链整合包 (.mrpack)");
        }
        return QStringLiteral("直链文件下载");
    case core::DownloadLinkKind::ManifestApi:
        return QStringLiteral("官方清单接口");
    case core::DownloadLinkKind::ProjectPage:
        return QStringLiteral("官方项目页");
    }
    return QStringLiteral("下载链接");
}

QString releaseTypeText(const std::string& type)
{
    if (type == "release") {
        return QStringLiteral("正式版");
    }
    if (type == "beta") {
        return QStringLiteral("测试版");
    }
    if (type == "alpha") {
        return QStringLiteral("预览版");
    }
    return textFromStd(type);
}

QString loaderText(const std::string& loader)
{
    if (loader == "fabric") {
        return QStringLiteral("Fabric");
    }
    if (loader == "forge") {
        return QStringLiteral("Forge");
    }
    if (loader == "neoforge") {
        return QStringLiteral("NeoForge");
    }
    if (loader == "quilt") {
        return QStringLiteral("Quilt");
    }
    if (loader == "paper") {
        return QStringLiteral("Paper");
    }
    if (loader == "velocity") {
        return QStringLiteral("Velocity");
    }
    if (loader == "waterfall") {
        return QStringLiteral("Waterfall");
    }
    return textFromStd(loader);
}

QString shortProviderStatus(const application::ProviderFetchStatus& status)
{
    const QString name = providerDisplayName(status.provider);
    if (status.error == application::ContentError::None) {
        return QStringLiteral("%1 %2 项").arg(name).arg(status.count);
    }
    if (status.error == application::ContentError::ApiKeyRequired) {
        return QStringLiteral("%1 未配置密钥").arg(name);
    }
    if (status.error == application::ContentError::Timeout) {
        return QStringLiteral("%1 超时").arg(name);
    }
    if (status.error == application::ContentError::RateLimited) {
        return QStringLiteral("%1 限流").arg(name);
    }
    return QStringLiteral("%1 暂不可用").arg(name);
}

void repolishWidget(QWidget* widget)
{
    if (!widget) {
        return;
    }
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

} // namespace

ContentMarketPage::ContentMarketPage(application::ContentController* controller, QWidget* parent)
    : PageScaffold(parent)
{
    header()->setContent(QStringLiteral("模组市场"),
                         QStringLiteral("多市场浏览模组与资源，自动获取热门整合包与下载链接"),
                         QStringLiteral("多市场"));

    m_content = new QWidget;
    auto* rootLayout = new QVBoxLayout(m_content);
    rootLayout->setContentsMargins(24, 16, 24, 20);
    rootLayout->setSpacing(10);

    // Mode switcher bar (shown when PopularModpacksController is attached)
    m_modeBar = new QWidget(m_content);
    auto* modeRow = new QHBoxLayout(m_modeBar);
    modeRow->setContentsMargins(0, 0, 0, 0);
    modeRow->setSpacing(8);
    m_tabSearch = new QPushButton(QStringLiteral("多市场搜索"), m_modeBar);
    m_tabSearch->setObjectName(QStringLiteral("MarketTabSearch"));
    m_tabSearch->setCursor(Qt::PointingHandCursor);
    m_tabSearch->setAutoDefault(false);
    m_tabPopular = new QPushButton(QStringLiteral("热门整合包"), m_modeBar);
    m_tabPopular->setObjectName(QStringLiteral("MarketTabPopular"));
    m_tabPopular->setCursor(Qt::PointingHandCursor);
    m_tabPopular->setAutoDefault(false);
    m_modeHint = new QLabel(
        QStringLiteral("支持 Modrinth · CurseForge · Hangar · FTB · Technic"), m_modeBar);
    m_modeHint->setObjectName(QStringLiteral("DetailNote"));
    modeRow->addWidget(m_tabSearch);
    modeRow->addWidget(m_tabPopular);
    modeRow->addStretch(1);
    modeRow->addWidget(m_modeHint);
    m_modeBar->hide();
    rootLayout->addWidget(m_modeBar);

    m_modeStack = new QStackedWidget(m_content);
    rootLayout->addWidget(m_modeStack, 1);

    // ================= VIEW 0: MULTI-MARKET SEARCH =================
    m_searchPage = new QWidget(m_modeStack);
    auto* layout = new QVBoxLayout(m_searchPage);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_provider = new ComboBox(m_searchPage);
    m_provider->setObjectName(QStringLiteral("MarketProvider"));
    m_provider->setAccessibleName(QStringLiteral("内容市场来源"));
    m_provider->addItem(QStringLiteral("Modrinth"), static_cast<int>(core::ContentProvider::Modrinth));
    m_provider->addItem(QStringLiteral("CurseForge"), static_cast<int>(core::ContentProvider::CurseForge));
    m_provider->addItem(QStringLiteral("Hangar (Paper)"), static_cast<int>(core::ContentProvider::Hangar));
    m_provider->addItem(QStringLiteral("FTB 整合包"), static_cast<int>(core::ContentProvider::Ftb));
    m_provider->addItem(QStringLiteral("Technic 整合包"), static_cast<int>(core::ContentProvider::Technic));

    m_kind = new ComboBox(m_searchPage);
    m_kind->setObjectName(QStringLiteral("MarketKind"));
    m_kind->setAccessibleName(QStringLiteral("资源类型"));

    m_sort = new ComboBox(m_searchPage);
    m_sort->setObjectName(QStringLiteral("MarketSort"));
    m_sort->setAccessibleName(QStringLiteral("排序方式"));
    m_sort->addItem(QStringLiteral("按相关度"), static_cast<int>(core::ContentSort::Relevance));
    m_sort->addItem(QStringLiteral("热门下载"), static_cast<int>(core::ContentSort::Downloads));
    m_sort->addItem(QStringLiteral("最近更新"), static_cast<int>(core::ContentSort::Updated));

    m_filterGrid = new QGridLayout();
    m_filterGrid->setContentsMargins(0, 0, 0, 0);
    m_filterGrid->setHorizontalSpacing(8);
    m_filterGrid->setVerticalSpacing(8);
    m_filterGrid->addWidget(m_provider, 0, 0);
    m_filterGrid->addWidget(m_kind, 0, 1);
    m_filterGrid->addWidget(m_sort, 0, 2);
    m_filterGrid->setColumnStretch(3, 1);
    layout->addLayout(m_filterGrid);
    layout->addSpacing(8);

    m_searchText = new QLineEdit(m_searchPage);
    m_searchText->setObjectName(QStringLiteral("MarketSearchInput"));
    m_searchText->setPlaceholderText(QStringLiteral("搜索模组、整合包或插件名称（留空可按热门浏览）"));
    m_searchText->setClearButtonEnabled(true);
    m_searchText->setMaxLength(200);
    m_searchText->setAccessibleName(QStringLiteral("搜索关键词"));
    m_gameVersion = new QLineEdit(m_searchPage);
    m_gameVersion->setObjectName(QStringLiteral("MarketVersionInput"));
    m_gameVersion->setPlaceholderText(QStringLiteral("MC 版本（可选）"));
    m_gameVersion->setClearButtonEnabled(true);
    m_gameVersion->setMaxLength(32);
    m_gameVersion->setFixedWidth(146);
    m_gameVersion->setAccessibleName(QStringLiteral("Minecraft 版本筛选"));
    m_loader = new ComboBox(m_searchPage);
    m_loader->setObjectName(QStringLiteral("MarketLoader"));
    m_loader->setAccessibleName(QStringLiteral("加载器筛选"));
    m_searchButton = new QPushButton(QStringLiteral("搜索"), m_searchPage);
    m_searchButton->setObjectName(QStringLiteral("MarketSearch"));
    m_searchButton->setCursor(Qt::PointingHandCursor);
    m_searchButton->setAutoDefault(false);
    m_searchButton->setAccessibleName(QStringLiteral("搜索市场"));

    m_searchGrid = new QGridLayout();
    m_searchGrid->setContentsMargins(0, 0, 0, 0);
    m_searchGrid->setHorizontalSpacing(8);
    m_searchGrid->setVerticalSpacing(8);
    m_searchGrid->addWidget(m_searchText, 0, 0);
    m_searchGrid->addWidget(m_gameVersion, 0, 1);
    m_searchGrid->addWidget(m_loader, 0, 2);
    m_searchGrid->addWidget(m_searchButton, 0, 3);
    m_searchGrid->setColumnStretch(0, 1);
    layout->addLayout(m_searchGrid);
    layout->addSpacing(12);

    auto* divider = new QFrame(m_searchPage);
    divider->setObjectName(QStringLiteral("Divider"));
    divider->setFixedHeight(1);
    layout->addWidget(divider);
    layout->addSpacing(12);

    m_body = new QBoxLayout(QBoxLayout::LeftToRight);
    m_body->setContentsMargins(0, 0, 0, 0);
    m_body->setSpacing(20);

    m_resultsPane = new QFrame(m_searchPage);
    m_resultsPane->setObjectName(QStringLiteral("VoxelCard"));
    m_resultsPane->setMaximumWidth(340);
    auto* resultsLayout = new QVBoxLayout(m_resultsPane);
    resultsLayout->setContentsMargins(14, 12, 14, 12);
    resultsLayout->setSpacing(6);
    auto* resultsTitle = new QLabel(QStringLiteral("搜索结果"), m_resultsPane);
    resultsTitle->setObjectName(QStringLiteral("SectionTitle"));
    resultsLayout->addWidget(resultsTitle);
    m_resultsSummary = new QLabel(m_resultsPane);
    m_resultsSummary->setObjectName(QStringLiteral("DetailNote"));
    m_resultsSummary->setWordWrap(true);
    resultsLayout->addWidget(m_resultsSummary);
    m_results = new QListWidget(m_resultsPane);
    m_results->setObjectName(QStringLiteral("MarketResults"));
    m_results->setAccessibleName(QStringLiteral("模组搜索结果"));
    m_results->setWordWrap(true);
    m_results->setUniformItemSizes(true);
    m_results->setMinimumHeight(220);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    resultsLayout->addWidget(m_results, 1);
    auto* pager = new QHBoxLayout();
    pager->setContentsMargins(0, 0, 0, 0);
    pager->setSpacing(8);
    m_previousPage = new QPushButton(QStringLiteral("上一页"), m_resultsPane);
    m_previousPage->setObjectName(QStringLiteral("DialogAction"));
    m_previousPage->setAutoDefault(false);
    m_nextPage = new QPushButton(QStringLiteral("下一页"), m_resultsPane);
    m_nextPage->setObjectName(QStringLiteral("DialogAction"));
    m_nextPage->setAutoDefault(false);
    m_pageLabel = new QLabel(m_resultsPane);
    m_pageLabel->setObjectName(QStringLiteral("PagerLabel"));
    m_pageLabel->setAlignment(Qt::AlignCenter);
    pager->addWidget(m_previousPage);
    pager->addWidget(m_pageLabel, 1);
    pager->addWidget(m_nextPage);
    resultsLayout->addLayout(pager);

    m_bodyDivider = new QFrame(m_searchPage);
    m_bodyDivider->setObjectName(QStringLiteral("VDivider"));
    m_bodyDivider->setFixedWidth(1);

    m_detailPane = new QFrame(m_searchPage);
    m_detailPane->setObjectName(QStringLiteral("VoxelCard"));
    auto* detailLayout = new QVBoxLayout(m_detailPane);
    detailLayout->setContentsMargins(16, 14, 16, 14);
    detailLayout->setSpacing(6);

    auto* titleRow = new QHBoxLayout();
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(8);
    m_projectTitle = new QLabel(m_detailPane);
    m_projectTitle->setObjectName(QStringLiteral("MarketProjectTitle"));
    m_projectTitle->setTextFormat(Qt::PlainText);
    m_projectTitle->setWordWrap(true);
    m_openProjectPage = new QPushButton(QStringLiteral("打开项目页"), m_detailPane);
    m_openProjectPage->setObjectName(QStringLiteral("DialogAction"));
    m_openProjectPage->setCursor(Qt::PointingHandCursor);
    m_openProjectPage->setAutoDefault(false);
    m_openProjectPage->hide();
    titleRow->addWidget(m_projectTitle, 1);
    titleRow->addWidget(m_openProjectPage, 0, Qt::AlignTop);
    detailLayout->addLayout(titleRow);

    m_projectDescription = new QLabel(m_detailPane);
    m_projectDescription->setObjectName(QStringLiteral("MarketProjectDescription"));
    m_projectDescription->setTextFormat(Qt::PlainText);
    m_projectDescription->setWordWrap(true);
    detailLayout->addWidget(m_projectDescription);
    m_projectMeta = new QLabel(m_detailPane);
    m_projectMeta->setObjectName(QStringLiteral("DetailLabel"));
    m_projectMeta->setTextFormat(Qt::PlainText);
    detailLayout->addWidget(m_projectMeta);
    m_filterLabel = new QLabel(m_detailPane);
    m_filterLabel->setObjectName(QStringLiteral("DetailNote"));
    m_filterLabel->setTextFormat(Qt::PlainText);
    m_filterLabel->setWordWrap(true);
    detailLayout->addWidget(m_filterLabel);
    detailLayout->addSpacing(4);

    m_versionsTitle = new QLabel(m_detailPane);
    m_versionsTitle->setObjectName(QStringLiteral("SectionTitle"));
    m_versionsTitle->setTextFormat(Qt::PlainText);
    detailLayout->addWidget(m_versionsTitle);
    m_versions = new QListWidget(m_detailPane);
    m_versions->setObjectName(QStringLiteral("MarketVersions"));
    m_versions->setAccessibleName(QStringLiteral("模组版本列表"));
    m_versions->setWordWrap(true);
    m_versions->setUniformItemSizes(true);
    m_versions->setMinimumHeight(110);
    m_versions->setSelectionMode(QAbstractItemView::SingleSelection);
    detailLayout->addWidget(m_versions);

    m_dependency = new QLabel(m_detailPane);
    m_dependency->setObjectName(QStringLiteral("MarketDependency"));
    m_dependency->setTextFormat(Qt::PlainText);
    m_dependency->setWordWrap(true);
    detailLayout->addWidget(m_dependency);

    m_versionLinkBox = new QFrame(m_detailPane);
    m_versionLinkBox->setObjectName(QStringLiteral("MarketLinkBox"));
    auto* vLinkLayout = new QVBoxLayout(m_versionLinkBox);
    vLinkLayout->setContentsMargins(10, 8, 10, 8);
    vLinkLayout->setSpacing(6);
    m_versionLinkBadge = new QLabel(m_versionLinkBox);
    m_versionLinkBadge->setObjectName(QStringLiteral("DetailLabel"));
    m_versionLinkBadge->setTextFormat(Qt::PlainText);
    vLinkLayout->addWidget(m_versionLinkBadge);
    auto* vLinkRow = new QHBoxLayout();
    vLinkRow->setContentsMargins(0, 0, 0, 0);
    vLinkRow->setSpacing(6);
    m_versionDownloadLink = new QLineEdit(m_versionLinkBox);
    m_versionDownloadLink->setObjectName(QStringLiteral("MarketDownloadLink"));
    m_versionDownloadLink->setReadOnly(true);
    m_versionCopyLink = new QPushButton(QStringLiteral("复制链接"), m_versionLinkBox);
    m_versionCopyLink->setObjectName(QStringLiteral("MarketCopyLink"));
    m_versionCopyLink->setCursor(Qt::PointingHandCursor);
    m_versionCopyLink->setAutoDefault(false);
    m_versionOpenLink = new QPushButton(QStringLiteral("浏览器打开"), m_versionLinkBox);
    m_versionOpenLink->setObjectName(QStringLiteral("MarketOpenLink"));
    m_versionOpenLink->setCursor(Qt::PointingHandCursor);
    m_versionOpenLink->setAutoDefault(false);
    vLinkRow->addWidget(m_versionDownloadLink, 1);
    vLinkRow->addWidget(m_versionCopyLink);
    vLinkRow->addWidget(m_versionOpenLink);
    vLinkLayout->addLayout(vLinkRow);
    m_versionLinkBox->hide();
    detailLayout->addWidget(m_versionLinkBox);

    m_status = new QLabel(m_detailPane);
    m_status->setObjectName(QStringLiteral("MarketStatus"));
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    detailLayout->addWidget(m_status);

    m_importDownloaded = new QPushButton(QStringLiteral("导入此整合包为新实例"), m_detailPane);
    m_importDownloaded->setObjectName(QStringLiteral("MarketImportPack"));
    m_importDownloaded->setCursor(Qt::PointingHandCursor);
    m_importDownloaded->setAutoDefault(false);
    m_importDownloaded->hide();
    detailLayout->addWidget(m_importDownloaded, 0, Qt::AlignLeft);

    m_errorNotice = new QFrame(m_detailPane);
    m_errorNotice->setObjectName(QStringLiteral("ErrorNotice"));
    auto* errorLayout = new QVBoxLayout(m_errorNotice);
    errorLayout->setContentsMargins(12, 10, 12, 10);
    m_errorLabel = new QLabel(m_errorNotice);
    m_errorLabel->setObjectName(QStringLiteral("ErrorTitle"));
    m_errorLabel->setTextFormat(Qt::PlainText);
    m_errorLabel->setWordWrap(true);
    errorLayout->addWidget(m_errorLabel);
    detailLayout->addWidget(m_errorNotice);

    m_note = new QLabel(
        QStringLiteral("下载只保存校验后的文件，不会修改当前游戏。安装前请确认加载器与游戏版本匹配；"
                       "启动器不会自动安装前置或加载器。"),
        m_detailPane);
    m_note->setObjectName(QStringLiteral("DetailNote"));
    m_note->setWordWrap(true);
    detailLayout->addWidget(m_note);
    detailLayout->addStretch(1);

    m_body->addWidget(m_resultsPane, 0);
    m_body->addWidget(m_bodyDivider, 0);
    m_body->addWidget(m_detailPane, 1);
    layout->addLayout(m_body);
    m_modeStack->addWidget(m_searchPage);

    // ================= VIEW 1: POPULAR MODPACKS AUTO-DISCOVERY =================
    m_popularPage = new QWidget(m_modeStack);
    auto* popLayout = new QVBoxLayout(m_popularPage);
    popLayout->setContentsMargins(0, 0, 0, 0);
    popLayout->setSpacing(10);

    m_popularProvider = new ComboBox(m_popularPage);
    m_popularProvider->setObjectName(QStringLiteral("PopularProvider"));
    m_popularProvider->setAccessibleName(QStringLiteral("热门整合包市场筛选"));
    m_popularProvider->addItem(QStringLiteral("全部市场"), -1);
    m_popularProvider->addItem(QStringLiteral("Modrinth"), static_cast<int>(core::ContentProvider::Modrinth));
    m_popularProvider->addItem(QStringLiteral("FTB"), static_cast<int>(core::ContentProvider::Ftb));
    m_popularProvider->addItem(QStringLiteral("Technic"), static_cast<int>(core::ContentProvider::Technic));
    m_popularProvider->addItem(QStringLiteral("CurseForge"), static_cast<int>(core::ContentProvider::CurseForge));

    m_popularGameVersion = new QLineEdit(m_popularPage);
    m_popularGameVersion->setObjectName(QStringLiteral("PopularVersionInput"));
    m_popularGameVersion->setPlaceholderText(QStringLiteral("MC 版本（可选）"));
    m_popularGameVersion->setClearButtonEnabled(true);
    m_popularGameVersion->setMaxLength(32);

    m_popularLoader = new ComboBox(m_popularPage);
    m_popularLoader->setObjectName(QStringLiteral("PopularLoader"));
    m_popularLoader->addItem(QStringLiteral("全部加载器"), QString());
    m_popularLoader->addItem(QStringLiteral("Fabric"), QStringLiteral("fabric"));
    m_popularLoader->addItem(QStringLiteral("Forge"), QStringLiteral("forge"));
    m_popularLoader->addItem(QStringLiteral("NeoForge"), QStringLiteral("neoforge"));
    m_popularLoader->addItem(QStringLiteral("Quilt"), QStringLiteral("quilt"));

    m_popularRefresh = new QPushButton(QStringLiteral("刷新热门"), m_popularPage);
    m_popularRefresh->setObjectName(QStringLiteral("PopularRefresh"));
    m_popularRefresh->setCursor(Qt::PointingHandCursor);
    m_popularRefresh->setAutoDefault(false);

    m_popularFilterGrid = new QGridLayout();
    m_popularFilterGrid->setContentsMargins(0, 0, 0, 0);
    m_popularFilterGrid->setHorizontalSpacing(8);
    m_popularFilterGrid->setVerticalSpacing(8);
    m_popularFilterGrid->addWidget(m_popularProvider, 0, 0);
    m_popularFilterGrid->addWidget(m_popularGameVersion, 0, 1);
    m_popularFilterGrid->addWidget(m_popularLoader, 0, 2);
    m_popularFilterGrid->addWidget(m_popularRefresh, 0, 3);
    m_popularFilterGrid->setColumnStretch(4, 1);
    popLayout->addLayout(m_popularFilterGrid);

    m_popularStatusStrip = new QLabel(QStringLiteral("打开此页会自动从多个市场获取热门整合包与下载链接。"), m_popularPage);
    m_popularStatusStrip->setObjectName(QStringLiteral("PopularStatusStrip"));
    m_popularStatusStrip->setTextFormat(Qt::PlainText);
    m_popularStatusStrip->setWordWrap(true);
    popLayout->addWidget(m_popularStatusStrip);

    m_popularBody = new QBoxLayout(QBoxLayout::LeftToRight);
    m_popularBody->setContentsMargins(0, 0, 0, 0);
    m_popularBody->setSpacing(20);

    m_popularResultsPane = new QFrame(m_popularPage);
    m_popularResultsPane->setObjectName(QStringLiteral("VoxelCard"));
    m_popularResultsPane->setMaximumWidth(350);
    auto* popResLayout = new QVBoxLayout(m_popularResultsPane);
    popResLayout->setContentsMargins(14, 12, 14, 12);
    popResLayout->setSpacing(6);
    auto* popListTitle = new QLabel(QStringLiteral("热门整合包排行"), m_popularResultsPane);
    popListTitle->setObjectName(QStringLiteral("SectionTitle"));
    popResLayout->addWidget(popListTitle);
    m_popularSummary = new QLabel(m_popularResultsPane);
    m_popularSummary->setObjectName(QStringLiteral("DetailNote"));
    m_popularSummary->setWordWrap(true);
    popResLayout->addWidget(m_popularSummary);
    m_popularResults = new QListWidget(m_popularResultsPane);
    m_popularResults->setObjectName(QStringLiteral("PopularResults"));
    m_popularResults->setAccessibleName(QStringLiteral("热门整合包列表"));
    m_popularResults->setWordWrap(true);
    m_popularResults->setUniformItemSizes(true);
    m_popularResults->setMinimumHeight(240);
    m_popularResults->setSelectionMode(QAbstractItemView::SingleSelection);
    popResLayout->addWidget(m_popularResults, 1);

    m_popularBodyDivider = new QFrame(m_popularPage);
    m_popularBodyDivider->setObjectName(QStringLiteral("VDivider"));
    m_popularBodyDivider->setFixedWidth(1);

    m_popularDetailPane = new QFrame(m_popularPage);
    m_popularDetailPane->setObjectName(QStringLiteral("VoxelCard"));
    auto* popDetailLayout = new QVBoxLayout(m_popularDetailPane);
    popDetailLayout->setContentsMargins(16, 14, 16, 14);
    popDetailLayout->setSpacing(8);

    m_popularTitle = new QLabel(m_popularDetailPane);
    m_popularTitle->setObjectName(QStringLiteral("MarketProjectTitle"));
    m_popularTitle->setTextFormat(Qt::PlainText);
    m_popularTitle->setWordWrap(true);
    popDetailLayout->addWidget(m_popularTitle);

    m_popularDescription = new QLabel(m_popularDetailPane);
    m_popularDescription->setObjectName(QStringLiteral("MarketProjectDescription"));
    m_popularDescription->setTextFormat(Qt::PlainText);
    m_popularDescription->setWordWrap(true);
    popDetailLayout->addWidget(m_popularDescription);

    m_popularMeta = new QLabel(m_popularDetailPane);
    m_popularMeta->setObjectName(QStringLiteral("DetailLabel"));
    m_popularMeta->setTextFormat(Qt::PlainText);
    m_popularMeta->setWordWrap(true);
    popDetailLayout->addWidget(m_popularMeta);

    m_popularLinkBox = new QFrame(m_popularDetailPane);
    m_popularLinkBox->setObjectName(QStringLiteral("PopularLinkBox"));
    auto* pLinkLayout = new QVBoxLayout(m_popularLinkBox);
    pLinkLayout->setContentsMargins(12, 10, 12, 10);
    pLinkLayout->setSpacing(8);
    m_popularLinkBadge = new QLabel(m_popularLinkBox);
    m_popularLinkBadge->setObjectName(QStringLiteral("SectionTitle"));
    m_popularLinkBadge->setTextFormat(Qt::PlainText);
    m_popularLinkBadge->setWordWrap(true);
    pLinkLayout->addWidget(m_popularLinkBadge);
    m_popularDownloadUrl = new QLineEdit(m_popularLinkBox);
    m_popularDownloadUrl->setObjectName(QStringLiteral("PopularDownloadUrl"));
    m_popularDownloadUrl->setReadOnly(true);
    m_popularDownloadUrl->setAccessibleName(QStringLiteral("自动获取的整合包下载链接"));
    pLinkLayout->addWidget(m_popularDownloadUrl);

    auto* linkButtons = new QHBoxLayout();
    linkButtons->setContentsMargins(0, 0, 0, 0);
    linkButtons->setSpacing(8);
    m_popularCopyLink = new QPushButton(QStringLiteral("复制下载链接"), m_popularLinkBox);
    m_popularCopyLink->setObjectName(QStringLiteral("PopularCopyLink"));
    m_popularCopyLink->setCursor(Qt::PointingHandCursor);
    m_popularCopyLink->setAutoDefault(false);
    m_popularOpenLink = new QPushButton(QStringLiteral("浏览器打开"), m_popularLinkBox);
    m_popularOpenLink->setObjectName(QStringLiteral("PopularOpenLink"));
    m_popularOpenLink->setCursor(Qt::PointingHandCursor);
    m_popularOpenLink->setAutoDefault(false);
    m_popularOpenPage = new QPushButton(QStringLiteral("官方项目页"), m_popularLinkBox);
    m_popularOpenPage->setObjectName(QStringLiteral("PopularOpenPage"));
    m_popularOpenPage->setCursor(Qt::PointingHandCursor);
    m_popularOpenPage->setAutoDefault(false);
    linkButtons->addWidget(m_popularCopyLink);
    linkButtons->addWidget(m_popularOpenLink);
    linkButtons->addWidget(m_popularOpenPage);
    linkButtons->addStretch(1);
    pLinkLayout->addLayout(linkButtons);
    m_popularLinkBox->hide();
    popDetailLayout->addWidget(m_popularLinkBox);

    m_popularStatus = new QLabel(m_popularDetailPane);
    m_popularStatus->setObjectName(QStringLiteral("MarketStatus"));
    m_popularStatus->setTextFormat(Qt::PlainText);
    m_popularStatus->setWordWrap(true);
    popDetailLayout->addWidget(m_popularStatus);

    m_popularImportPack = new QPushButton(QStringLiteral("一键导入此整合包"), m_popularDetailPane);
    m_popularImportPack->setObjectName(QStringLiteral("PopularImportPack"));
    m_popularImportPack->setCursor(Qt::PointingHandCursor);
    m_popularImportPack->setAutoDefault(false);
    m_popularImportPack->hide();
    popDetailLayout->addWidget(m_popularImportPack, 0, Qt::AlignLeft);

    m_popularErrorNotice = new QFrame(m_popularDetailPane);
    m_popularErrorNotice->setObjectName(QStringLiteral("ErrorNotice"));
    auto* popErrLayout = new QVBoxLayout(m_popularErrorNotice);
    popErrLayout->setContentsMargins(12, 10, 12, 10);
    m_popularErrorLabel = new QLabel(m_popularErrorNotice);
    m_popularErrorLabel->setObjectName(QStringLiteral("ErrorTitle"));
    m_popularErrorLabel->setTextFormat(Qt::PlainText);
    m_popularErrorLabel->setWordWrap(true);
    popErrLayout->addWidget(m_popularErrorLabel);
    m_popularErrorNotice->hide();
    popDetailLayout->addWidget(m_popularErrorNotice);

    m_popularNote = new QLabel(
        QStringLiteral("热门整合包与下载链接自动从 Modrinth、FTB、Technic（及已配密钥时的 CurseForge）获取；"
                       "Modrinth .mrpack 支持校验下载并导入为独立实例，游戏仍由你手动启动。"),
        m_popularDetailPane);
    m_popularNote->setObjectName(QStringLiteral("DetailNote"));
    m_popularNote->setWordWrap(true);
    popDetailLayout->addWidget(m_popularNote);
    popDetailLayout->addStretch(1);

    m_popularBody->addWidget(m_popularResultsPane, 0);
    m_popularBody->addWidget(m_popularBodyDivider, 0);
    m_popularBody->addWidget(m_popularDetailPane, 1);
    popLayout->addLayout(m_popularBody, 1);
    m_modeStack->addWidget(m_popularPage);

    setContent(m_content);
    m_actionBar = actionBar();

    // Initialize default Modrinth / Mod options
    syncKindsForProvider(core::ContentProvider::Modrinth, core::ContentKind::Mod);
    syncLoadersForKind(core::ContentKind::Mod, QString());

    // Wire mode switcher
    connect(m_tabSearch, &QPushButton::clicked, this, [this]() { setViewMode(ViewMode::Search); });
    connect(m_tabPopular, &QPushButton::clicked, this, [this]() {
        setViewMode(ViewMode::PopularModpacks);
        triggerPopularAutoLoadIfIdle();
    });

    // Wire search controls
    connect(m_provider, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const auto provider = static_cast<core::ContentProvider>(m_provider->currentData().toInt());
        const auto currentKind = static_cast<core::ContentKind>(m_kind->currentData().toInt());
        syncKindsForProvider(provider, currentKind);
        const auto nextKind = static_cast<core::ContentKind>(m_kind->currentData().toInt());
        syncLoadersForKind(nextKind, m_loader->currentData().toString());
        updateSearchState();
    });
    connect(m_kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const auto kind = static_cast<core::ContentKind>(m_kind->currentData().toInt());
        syncLoadersForKind(kind, m_loader->currentData().toString());
        updateSearchState();
    });
    connect(m_searchButton, &QPushButton::clicked, this, [this]() { submitSearch(0); });
    connect(m_searchText, &QLineEdit::returnPressed, this, [this]() { submitSearch(0); });
    connect(m_gameVersion, &QLineEdit::returnPressed, this, [this]() { submitSearch(0); });
    connect(m_results, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_controller || !m_results->item(row) || m_snapshot.phase == application::ContentPhase::Downloading
            || m_snapshot.phase == application::ContentPhase::Cancelling) {
            return;
        }
        const QString projectId = m_results->item(row)->data(Qt::UserRole).toString();
        if (projectId.isEmpty()) {
            return;
        }
        m_selectedVersionId.clear();
        m_lastProjectId = projectId;
        m_controller->selectProject(projectId);
    });
    connect(m_versions, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_versions->item(row)) {
            if (m_snapshot.phase != application::ContentPhase::Downloading
                && m_snapshot.phase != application::ContentPhase::Cancelling) {
                m_selectedVersionId.clear();
            }
        } else {
            m_selectedVersionId = m_versions->item(row)->data(Qt::UserRole).toString();
        }
        updateDependency();
        updateVersionLinkBox();
        updateActionBar();
    });
    connect(m_previousPage, &QPushButton::clicked, this, [this]() {
        if (!m_controller) {
            return;
        }
        core::ContentQuery query = m_snapshot.query;
        const int limit = query.limit > 0 ? query.limit : 20;
        query.offset = std::max(0, query.offset - limit);
        m_controller->search(query);
    });
    connect(m_nextPage, &QPushButton::clicked, this, [this]() {
        if (!m_controller) {
            return;
        }
        core::ContentQuery query = m_snapshot.query;
        const int limit = query.limit > 0 ? query.limit : 20;
        query.offset = query.offset + limit;
        m_controller->search(query);
    });
    connect(m_openProjectPage, &QPushButton::clicked, this, [this]() {
        if (m_snapshot.selectedProject && !m_snapshot.selectedProject->pageUrl.empty()) {
            emit openExternalUrlRequested(textFromStd(m_snapshot.selectedProject->pageUrl));
        }
    });
    connect(m_versionCopyLink, &QPushButton::clicked, this, [this]() {
        copyToClipboard(m_versionDownloadLink->text(), m_versionCopyLink, QStringLiteral("复制链接"));
    });
    connect(m_versionOpenLink, &QPushButton::clicked, this, [this]() {
        if (!m_versionDownloadLink->text().isEmpty()) {
            emit openExternalUrlRequested(m_versionDownloadLink->text());
        }
    });
    connect(m_importDownloaded, &QPushButton::clicked, this, [this]() {
        if (!m_snapshot.downloadPath.isEmpty()) {
            emit importDownloadedModpackRequested(m_snapshot.downloadPath);
        }
    });

    // Wire popular modpacks controls
    connect(m_popularRefresh, &QPushButton::clicked, this, [this]() { submitPopularRefresh(); });
    connect(m_popularGameVersion, &QLineEdit::returnPressed, this, [this]() { submitPopularRefresh(); });
    connect(m_popularResults, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_popularController || !m_popularResults->item(row)
            || m_popularSnapshot.phase == application::PopularModpacksPhase::Downloading
            || m_popularSnapshot.phase == application::PopularModpacksPhase::Cancelling) {
            return;
        }
        const auto provider = static_cast<core::ContentProvider>(
            m_popularResults->item(row)->data(Qt::UserRole + 1).toInt());
        const QString packId = m_popularResults->item(row)->data(Qt::UserRole).toString();
        if (!packId.isEmpty()) {
            m_popularController->selectPack(provider, packId);
        }
    });
    connect(m_popularCopyLink, &QPushButton::clicked, this, [this]() {
        copyToClipboard(m_popularDownloadUrl->text(), m_popularCopyLink, QStringLiteral("复制下载链接"));
    });
    connect(m_popularOpenLink, &QPushButton::clicked, this, [this]() {
        if (!m_popularDownloadUrl->text().isEmpty()) {
            emit openExternalUrlRequested(m_popularDownloadUrl->text());
        }
    });
    connect(m_popularOpenPage, &QPushButton::clicked, this, [this]() {
        if (m_popularSnapshot.selectedPack && !m_popularSnapshot.selectedPack->pageUrl.empty()) {
            emit openExternalUrlRequested(textFromStd(m_popularSnapshot.selectedPack->pageUrl));
        }
    });
    connect(m_popularImportPack, &QPushButton::clicked, this, [this]() {
        if (!m_popularSnapshot.downloadPath.isEmpty()) {
            emit importDownloadedModpackRequested(m_popularSnapshot.downloadPath);
        }
    });

    connect(m_actionBar, &PrimaryActionBar::primaryClicked, this, &ContentMarketPage::handlePrimary);
    connect(m_actionBar, &PrimaryActionBar::secondaryClicked, this, &ContentMarketPage::handleSecondary);

    setController(controller);
    updateModeSwitcher();
    updateResponsiveLayout();
}

void ContentMarketPage::setController(application::ContentController* controller)
{
    if (m_controller.data() == controller) {
        if (!m_initialized) {
            setSnapshot({});
        }
        return;
    }
    if (m_controller) {
        disconnect(m_controller.data(), &application::ContentController::changed,
                   this, &ContentMarketPage::setSnapshot);
    }
    m_controller = controller;
    m_selectedVersionId.clear();
    m_lastProjectId.clear();
    m_initialized = false;
    if (m_controller) {
        connect(m_controller.data(), &application::ContentController::changed,
                this, &ContentMarketPage::setSnapshot);
        setSnapshot(m_controller->snapshot());
    } else {
        setSnapshot({});
    }
}

application::ContentController* ContentMarketPage::controller() const
{
    return m_controller.data();
}

void ContentMarketPage::setPopularModpacksController(application::PopularModpacksController* controller)
{
    if (m_popularController.data() == controller) {
        updateModeSwitcher();
        return;
    }
    if (m_popularController) {
        disconnect(m_popularController.data(), &application::PopularModpacksController::changed,
                   this, &ContentMarketPage::setPopularSnapshot);
    }
    m_popularController = controller;
    m_popularInitialized = false;
    if (m_popularController) {
        connect(m_popularController.data(), &application::PopularModpacksController::changed,
                this, &ContentMarketPage::setPopularSnapshot);
        setPopularSnapshot(m_popularController->snapshot());
    } else {
        if (m_viewMode == ViewMode::PopularModpacks) {
            m_viewMode = ViewMode::Search;
        }
        setPopularSnapshot({});
    }
    updateModeSwitcher();
    updateActionBar();
}

application::PopularModpacksController* ContentMarketPage::popularModpacksController() const
{
    return m_popularController.data();
}

void ContentMarketPage::setModpackImportAvailable(bool available)
{
    if (m_modpackImportAvailable == available) {
        return;
    }
    m_modpackImportAvailable = available;
    updateActionBar();
    updatePopularDetail();
}

void ContentMarketPage::setViewMode(ViewMode mode)
{
    if (mode == ViewMode::PopularModpacks && !m_popularController) {
        mode = ViewMode::Search;
    }
    if (m_viewMode == mode) {
        updateModeSwitcher();
        return;
    }
    m_viewMode = mode;
    updateModeSwitcher();
    updateActionBar();
}

ContentMarketPage::ViewMode ContentMarketPage::viewMode() const
{
    return m_viewMode;
}

void ContentMarketPage::triggerPopularAutoLoadIfIdle()
{
    if (m_popularController
        && m_popularController->snapshot().phase == application::PopularModpacksPhase::Idle) {
        submitPopularRefresh();
    }
}

void ContentMarketPage::setSnapshot(const application::ContentSnapshot& snapshot)
{
    m_snapshot = snapshot;
    if (!m_initialized) {
        m_initialized = true;
        const QSignalBlocker b1(m_provider);
        const QSignalBlocker b2(m_kind);
        const QSignalBlocker b3(m_sort);
        const int provIdx = m_provider->findData(static_cast<int>(snapshot.query.provider));
        m_provider->setCurrentIndex(provIdx >= 0 ? provIdx : 0);
        syncKindsForProvider(snapshot.query.provider, snapshot.query.kind);
        const int sortIdx = m_sort->findData(static_cast<int>(snapshot.query.sort));
        m_sort->setCurrentIndex(sortIdx >= 0 ? sortIdx : 0);
        syncLoadersForKind(snapshot.query.kind, textFromStd(snapshot.query.loader));
        m_searchText->setText(textFromStd(snapshot.query.text));
        m_gameVersion->setText(textFromStd(snapshot.query.gameVersion));
    }

    const QString projectId = snapshot.selectedProject
        ? textFromStd(snapshot.selectedProject->id)
        : QString();
    if (projectId != m_lastProjectId) {
        m_selectedVersionId.clear();
        m_lastProjectId = projectId;
    }
    if (snapshot.phase == application::ContentPhase::Searching) {
        m_selectedVersionId.clear();
    }

    m_errorNotice->setVisible(snapshot.error != application::ContentError::None);
    if (snapshot.error != application::ContentError::None) {
        m_errorLabel->setText(QStringLiteral("错误码 %1 · %2")
                                  .arg(errorCode(snapshot.error),
                                       errorText(snapshot.error, snapshot.query.provider)));
    }

    updateResults();
    updateProject();
    updateVersions();
    updateSearchState();
    updateActionBar();
}

void ContentMarketPage::setPopularSnapshot(const application::PopularModpacksSnapshot& snapshot)
{
    m_popularSnapshot = snapshot;
    if (!m_popularInitialized) {
        m_popularInitialized = true;
        const QSignalBlocker b1(m_popularProvider);
        const QSignalBlocker b2(m_popularLoader);
        const int provData = snapshot.query.provider.has_value()
            ? static_cast<int>(*snapshot.query.provider)
            : -1;
        const int provIdx = m_popularProvider->findData(provData);
        m_popularProvider->setCurrentIndex(provIdx >= 0 ? provIdx : 0);
        m_popularGameVersion->setText(textFromStd(snapshot.query.gameVersion));
        const int loadIdx = m_popularLoader->findData(textFromStd(snapshot.query.loader));
        m_popularLoader->setCurrentIndex(loadIdx >= 0 ? loadIdx : 0);
    }

    m_popularErrorNotice->setVisible(snapshot.error != application::ContentError::None);
    if (snapshot.error != application::ContentError::None) {
        const auto prov = snapshot.selectedPack
            ? snapshot.selectedPack->provider
            : snapshot.query.provider.value_or(core::ContentProvider::Modrinth);
        m_popularErrorLabel->setText(QStringLiteral("错误码 %1 · %2")
                                         .arg(errorCode(snapshot.error), errorText(snapshot.error, prov)));
    }

    updateModeSwitcher();
    updatePopularResults();
    updatePopularDetail();
    updatePopularState();
    updateActionBar();
}

void ContentMarketPage::focusPrimaryAction()
{
    if (m_viewMode == ViewMode::PopularModpacks) {
        if (m_popularRefresh->isEnabled()) {
            m_popularRefresh->setFocus(Qt::OtherFocusReason);
            if (auto* area = scrollArea()) {
                area->ensureWidgetVisible(m_modeBar->isVisible() ? m_modeBar : static_cast<QWidget*>(m_popularRefresh), 0, 16);
            }
            return;
        }
    } else if (m_searchText->isEnabled()) {
        m_searchText->setFocus(Qt::OtherFocusReason);
        if (auto* area = scrollArea()) {
            area->ensureWidgetVisible(m_modeBar->isVisible() ? m_modeBar : static_cast<QWidget*>(m_searchText), 0, 16);
        }
        return;
    }
    if (!m_actionBar->primaryButton()->isHidden()
        && m_actionBar->primaryButton()->isEnabled()) {
        m_actionBar->primaryButton()->setFocus(Qt::OtherFocusReason);
    }
}

void ContentMarketPage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateResponsiveLayout();
}

void ContentMarketPage::updateModeSwitcher()
{
    const bool hasPopular = m_popularController != nullptr;
    m_modeBar->setVisible(hasPopular);
    m_modeStack->setCurrentIndex(m_viewMode == ViewMode::PopularModpacks && hasPopular ? 1 : 0);
    m_tabSearch->setProperty("active", m_viewMode == ViewMode::Search);
    m_tabPopular->setProperty("active", m_viewMode == ViewMode::PopularModpacks);
    if (m_popularSnapshot.phase == application::PopularModpacksPhase::Loading) {
        m_tabPopular->setText(QStringLiteral("热门整合包 · 获取中…"));
    } else if (!m_popularSnapshot.packs.empty()) {
        m_tabPopular->setText(QStringLiteral("热门整合包 (%1)").arg(m_popularSnapshot.packs.size()));
    } else {
        m_tabPopular->setText(QStringLiteral("热门整合包"));
    }
    repolishWidget(m_tabSearch);
    repolishWidget(m_tabPopular);
    header()->setTrailingText(m_viewMode == ViewMode::PopularModpacks
                                  ? QStringLiteral("热门整合包")
                                  : providerDisplayName(static_cast<core::ContentProvider>(m_provider->currentData().toInt())));
}

void ContentMarketPage::syncKindsForProvider(core::ContentProvider provider, core::ContentKind preferredKind)
{
    const QSignalBlocker blocker(m_kind);
    m_kind->clear();
    const core::ContentKind allKinds[] = {
        core::ContentKind::Mod,
        core::ContentKind::Modpack,
        core::ContentKind::Plugin,
        core::ContentKind::ResourcePack,
        core::ContentKind::Shader,
    };
    int selectIndex = 0;
    for (core::ContentKind kind : allKinds) {
        if (!core::providerSupportsKind(provider, kind)) {
            continue;
        }
        if (kind == preferredKind) {
            selectIndex = m_kind->count();
        }
        m_kind->addItem(kindDisplayName(kind), static_cast<int>(kind));
    }
    m_kind->setCurrentIndex(selectIndex);
    header()->setTrailingText(m_viewMode == ViewMode::PopularModpacks
                                  ? QStringLiteral("热门整合包")
                                  : providerDisplayName(provider));
}

void ContentMarketPage::syncLoadersForKind(core::ContentKind kind, const QString& preferredLoader)
{
    const QSignalBlocker blocker(m_loader);
    m_loader->clear();
    if (kind == core::ContentKind::Plugin) {
        m_loader->addItem(QStringLiteral("全部服务端"), QString());
        m_loader->addItem(QStringLiteral("Paper"), QStringLiteral("paper"));
        m_loader->addItem(QStringLiteral("Velocity"), QStringLiteral("velocity"));
        m_loader->addItem(QStringLiteral("Waterfall"), QStringLiteral("waterfall"));
    } else if (kind == core::ContentKind::ResourcePack || kind == core::ContentKind::Shader) {
        m_loader->addItem(QStringLiteral("无需加载器"), QString());
    } else {
        m_loader->addItem(QStringLiteral("全部加载器"), QString());
        m_loader->addItem(QStringLiteral("Fabric"), QStringLiteral("fabric"));
        m_loader->addItem(QStringLiteral("Forge"), QStringLiteral("forge"));
        m_loader->addItem(QStringLiteral("NeoForge"), QStringLiteral("neoforge"));
        m_loader->addItem(QStringLiteral("Quilt"), QStringLiteral("quilt"));
    }
    const int idx = m_loader->findData(preferredLoader);
    m_loader->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ContentMarketPage::updateResponsiveLayout()
{
    if (!m_body) {
        return;
    }
    const bool vertical = width() < 820;
    if (vertical) {
        m_body->setDirection(QBoxLayout::TopToBottom);
        m_body->setSpacing(16);
        m_bodyDivider->hide();
        m_resultsPane->setMaximumWidth(QWIDGETSIZE_MAX);
        m_resultsPane->setMinimumWidth(0);
        m_results->setMinimumHeight(170);

        m_popularBody->setDirection(QBoxLayout::TopToBottom);
        m_popularBody->setSpacing(16);
        m_popularBodyDivider->hide();
        m_popularResultsPane->setMaximumWidth(QWIDGETSIZE_MAX);
        m_popularResultsPane->setMinimumWidth(0);
        m_popularResults->setMinimumHeight(170);
    } else {
        m_body->setDirection(QBoxLayout::LeftToRight);
        m_body->setSpacing(20);
        m_bodyDivider->show();
        m_resultsPane->setMaximumWidth(330);
        m_resultsPane->setMinimumWidth(280);
        m_results->setMinimumHeight(220);

        m_popularBody->setDirection(QBoxLayout::LeftToRight);
        m_popularBody->setSpacing(20);
        m_popularBodyDivider->show();
        m_popularResultsPane->setMaximumWidth(340);
        m_popularResultsPane->setMinimumWidth(280);
        m_popularResults->setMinimumHeight(240);
    }
    m_modeHint->setVisible(!vertical);
    updateSearchLayout();
    updatePopularLayout();
}

void ContentMarketPage::updateSearchLayout()
{
    if (!m_searchGrid) {
        return;
    }
    m_searchGrid->removeWidget(m_searchText);
    m_searchGrid->removeWidget(m_gameVersion);
    m_searchGrid->removeWidget(m_loader);
    m_searchGrid->removeWidget(m_searchButton);
    for (int column = 0; column < 4; ++column) {
        m_searchGrid->setColumnStretch(column, 0);
    }
    if (width() < 820) {
        m_searchGrid->addWidget(m_searchText, 0, 0, 1, 4);
        m_searchGrid->addWidget(m_gameVersion, 1, 0);
        m_searchGrid->addWidget(m_loader, 1, 1);
        m_searchGrid->addWidget(m_searchButton, 1, 2);
        m_searchGrid->setColumnStretch(3, 1);
    } else {
        m_searchGrid->addWidget(m_searchText, 0, 0);
        m_searchGrid->addWidget(m_gameVersion, 0, 1);
        m_searchGrid->addWidget(m_loader, 0, 2);
        m_searchGrid->addWidget(m_searchButton, 0, 3);
        m_searchGrid->setColumnStretch(0, 1);
    }
}

void ContentMarketPage::updatePopularLayout()
{
    if (!m_popularFilterGrid) {
        return;
    }
    m_popularFilterGrid->removeWidget(m_popularProvider);
    m_popularFilterGrid->removeWidget(m_popularGameVersion);
    m_popularFilterGrid->removeWidget(m_popularLoader);
    m_popularFilterGrid->removeWidget(m_popularRefresh);
    for (int column = 0; column < 5; ++column) {
        m_popularFilterGrid->setColumnStretch(column, 0);
    }
    if (width() < 820) {
        m_popularFilterGrid->addWidget(m_popularProvider, 0, 0);
        m_popularFilterGrid->addWidget(m_popularGameVersion, 0, 1);
        m_popularFilterGrid->addWidget(m_popularLoader, 1, 0);
        m_popularFilterGrid->addWidget(m_popularRefresh, 1, 1);
        m_popularFilterGrid->setColumnStretch(2, 1);
    } else {
        m_popularFilterGrid->addWidget(m_popularProvider, 0, 0);
        m_popularFilterGrid->addWidget(m_popularGameVersion, 0, 1);
        m_popularFilterGrid->addWidget(m_popularLoader, 0, 2);
        m_popularFilterGrid->addWidget(m_popularRefresh, 0, 3);
        m_popularFilterGrid->setColumnStretch(4, 1);
    }
}

void ContentMarketPage::submitSearch(int offset)
{
    if (!m_controller) {
        return;
    }
    core::ContentQuery query;
    query.provider = static_cast<core::ContentProvider>(m_provider->currentData().toInt());
    query.kind = static_cast<core::ContentKind>(m_kind->currentData().toInt());
    query.sort = static_cast<core::ContentSort>(m_sort->currentData().toInt());
    query.text = m_searchText->text().trimmed().toStdString();
    query.gameVersion = m_gameVersion->text().trimmed().toStdString();
    query.loader = m_loader->currentData().toString().toStdString();
    query.offset = offset;
    query.limit = 20;
    m_selectedVersionId.clear();
    m_controller->search(query);
}

void ContentMarketPage::submitPopularRefresh()
{
    if (!m_popularController) {
        return;
    }
    core::PopularModpacksQuery query;
    const int providerData = m_popularProvider->currentData().toInt();
    if (providerData >= 0) {
        query.provider = static_cast<core::ContentProvider>(providerData);
    }
    query.gameVersion = m_popularGameVersion->text().trimmed().toStdString();
    query.loader = m_popularLoader->currentData().toString().toStdString();
    query.limitPerProvider = 8;
    m_popularController->refresh(query);
}

const core::ContentVersion* ContentMarketPage::selectedVersion() const
{
    for (const core::ContentVersion& version : m_snapshot.versions) {
        if (textFromStd(version.id) == m_selectedVersionId) {
            return &version;
        }
    }
    return nullptr;
}

QString ContentMarketPage::appliedFilterText() const
{
    const QString provider = providerDisplayName(m_snapshot.query.provider);
    const QString kind = kindDisplayName(m_snapshot.query.kind);
    const QString text = m_snapshot.query.text.empty()
        ? QStringLiteral("全部关键词")
        : QStringLiteral("关键词「%1」").arg(textFromStd(m_snapshot.query.text));
    const QString gameVersion = m_snapshot.query.gameVersion.empty()
        ? QStringLiteral("全部 MC 版本")
        : QStringLiteral("MC %1").arg(textFromStd(m_snapshot.query.gameVersion));
    const QString loader = m_snapshot.query.loader.empty()
        ? QStringLiteral("全部加载器")
        : loaderText(m_snapshot.query.loader);
    return QStringLiteral("当前筛选：%1 · %2 · %3 · %4 · %5")
        .arg(provider, kind, text, gameVersion, loader);
}

QString ContentMarketPage::errorText(application::ContentError error, core::ContentProvider provider) const
{
    const QString name = providerDisplayName(provider);
    switch (error) {
    case application::ContentError::None:
        return QStringLiteral("操作已完成。");
    case application::ContentError::InvalidRequest:
        return QStringLiteral("搜索或筛选条件无效，请调整后重试。");
    case application::ContentError::Network:
        return QStringLiteral("无法连接 %1，请检查网络后重试。").arg(name);
    case application::ContentError::Timeout:
        return QStringLiteral("连接 %1 超时，请稍后重试。").arg(name);
    case application::ContentError::InvalidResponse:
        return QStringLiteral("%1 返回了无法识别的数据，请稍后重试。").arg(name);
    case application::ContentError::RateLimited:
        return QStringLiteral("请求过于频繁，请稍后再试。");
    case application::ContentError::NotFound:
        return QStringLiteral("没有找到对应的项目或版本。");
    case application::ContentError::Storage:
        return QStringLiteral("无法保存下载文件，请检查下载目录。");
    case application::ContentError::Integrity:
        return QStringLiteral("下载文件校验失败，未保存到下载目录。");
    case application::ContentError::Cancelled:
        return QStringLiteral("操作已取消。");
    case application::ContentError::Conflict:
        return QStringLiteral("下载目录中已有同名但内容不同的文件，请先处理该文件。");
    case application::ContentError::ApiKeyRequired:
        return QStringLiteral("%1 需要配置自有 API 密钥（环境变量 HUSTMCL_CURSEFORGE_API_KEY），也可切换至 Modrinth、Hangar、FTB 或 Technic 免密钥使用。")
            .arg(name);
    }
    return QStringLiteral("操作失败，请稍后重试。");
}

QString ContentMarketPage::errorCode(application::ContentError error) const
{
    switch (error) {
    case application::ContentError::None:
        return QStringLiteral("NONE");
    case application::ContentError::InvalidRequest:
        return QStringLiteral("INVALID_REQUEST");
    case application::ContentError::Network:
        return QStringLiteral("NETWORK");
    case application::ContentError::Timeout:
        return QStringLiteral("TIMEOUT");
    case application::ContentError::InvalidResponse:
        return QStringLiteral("INVALID_RESPONSE");
    case application::ContentError::RateLimited:
        return QStringLiteral("RATE_LIMITED");
    case application::ContentError::NotFound:
        return QStringLiteral("NOT_FOUND");
    case application::ContentError::Storage:
        return QStringLiteral("STORAGE");
    case application::ContentError::Integrity:
        return QStringLiteral("INTEGRITY");
    case application::ContentError::Cancelled:
        return QStringLiteral("CANCELLED");
    case application::ContentError::Conflict:
        return QStringLiteral("CONFLICT");
    case application::ContentError::ApiKeyRequired:
        return QStringLiteral("API_KEY_REQUIRED");
    }
    return QStringLiteral("UNKNOWN");
}

void ContentMarketPage::copyToClipboard(const QString& text, QPushButton* feedbackButton, const QString& defaultLabel)
{
    if (text.isEmpty()) {
        return;
    }
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setText(text);
    }
    if (!feedbackButton) {
        return;
    }
    feedbackButton->setText(QStringLiteral("已复制链接"));
    const QPointer<QPushButton> buttonGuard(feedbackButton);
    QTimer::singleShot(1500, feedbackButton, [buttonGuard, defaultLabel]() {
        if (buttonGuard) {
            buttonGuard->setText(defaultLabel);
        }
    });
}

void ContentMarketPage::updateSearchState()
{
    const bool busy = m_snapshot.phase == application::ContentPhase::Searching
        || m_snapshot.phase == application::ContentPhase::LoadingVersions
        || m_snapshot.phase == application::ContentPhase::Downloading
        || m_snapshot.phase == application::ContentPhase::Cancelling;
    const bool fileBusy = m_snapshot.phase == application::ContentPhase::Downloading
        || m_snapshot.phase == application::ContentPhase::Cancelling;
    const bool hasController = m_controller != nullptr;
    const bool editable = hasController && !fileBusy;
    const auto selectedKind = static_cast<core::ContentKind>(m_kind->currentData().toInt());
    const bool loaderApplicable = selectedKind != core::ContentKind::ResourcePack
        && selectedKind != core::ContentKind::Shader;

    m_provider->setEnabled(editable);
    m_kind->setEnabled(editable && m_kind->count() > 1);
    const auto provider = static_cast<core::ContentProvider>(m_provider->currentData().toInt());
    const bool fixedOrder = provider == core::ContentProvider::Ftb || provider == core::ContentProvider::Technic;
    if (fixedOrder) {
        m_sort->setCurrentIndex(0);
        m_loader->setCurrentIndex(0);
    }
    m_sort->setItemText(0, fixedOrder ? QStringLiteral("市场默认排序") : QStringLiteral("按相关度"));
    m_sort->setEnabled(editable && !fixedOrder);
    m_searchText->setEnabled(editable);
    m_gameVersion->setEnabled(editable);
    m_loader->setEnabled(editable && loaderApplicable && !fixedOrder);
    m_searchButton->setEnabled(hasController && !busy);
    m_results->setEnabled(hasController && !busy && !m_snapshot.page.projects.empty());
    m_versions->setEnabled(hasController && !busy
                           && !m_snapshot.versions.empty()
                           && m_snapshot.selectedProject.has_value());
    const int limit = m_snapshot.page.limit > 0 ? m_snapshot.page.limit : 20;
    m_previousPage->setEnabled(hasController && !busy && m_snapshot.page.offset > 0);
    m_nextPage->setEnabled(hasController && !busy
                           && m_snapshot.page.offset + limit < m_snapshot.page.total);
}

void ContentMarketPage::updateResults()
{
    const int count = static_cast<int>(m_snapshot.page.projects.size());
    const int offset = m_snapshot.page.offset;
    const int total = m_snapshot.page.total;
    const QString provider = providerDisplayName(m_snapshot.query.provider);
    QString summary;
    if (m_snapshot.phase == application::ContentPhase::Searching) {
        summary = QStringLiteral("正在搜索 %1…").arg(provider);
    } else if (total > 0) {
        summary = QStringLiteral("找到 %1 个项目 · 第 %2–%3 项")
                      .arg(total)
                      .arg(offset + 1)
                      .arg(offset + count);
    } else if (m_snapshot.phase == application::ContentPhase::Ready
               || m_snapshot.phase == application::ContentPhase::Idle) {
        summary = m_snapshot.phase == application::ContentPhase::Idle
            ? QStringLiteral("选择市场与条件后开始搜索。")
            : QStringLiteral("没有找到匹配项目，可以调整筛选条件后重试。");
    } else {
        summary = QStringLiteral("暂时没有搜索结果。");
    }
    m_resultsSummary->setText(summary);
    m_pageLabel->setText(total > 0
                             ? QStringLiteral("%1–%2 / %3").arg(offset + 1).arg(offset + count).arg(total)
                             : QStringLiteral("没有结果"));

    const QSignalBlocker blocker(m_results);
    m_results->clear();
    const QString selectedId = m_snapshot.selectedProject
        ? textFromStd(m_snapshot.selectedProject->id)
        : QString();
    for (const core::ContentProject& project : m_snapshot.page.projects) {
        const QString id = textFromStd(project.id);
        const QString title = textFromStd(project.title);
        const QString description = textFromStd(project.description);
        auto* item = new QListWidgetItem(
            description.isEmpty() ? title : title + QLatin1Char('\n') + description,
            m_results);
        item->setData(Qt::UserRole, id);
        item->setToolTip(description);
        item->setSizeHint(QSize(0, 54));
        if (id == selectedId) {
            m_results->setCurrentItem(item);
        }
    }
}

void ContentMarketPage::updateProject()
{
    const core::ContentProject* project = m_snapshot.selectedProject
        ? &m_snapshot.selectedProject.value()
        : nullptr;
    if (!project) {
        m_projectTitle->setText(QStringLiteral("选择一个项目"));
        m_projectDescription->setText(
            QStringLiteral("从左侧搜索结果中选择模组、整合包或插件，查看简介、版本与下载链接。"));
        m_projectMeta->clear();
        m_filterLabel->setText(appliedFilterText());
        m_versionsTitle->setText(QStringLiteral("版本列表"));
        m_openProjectPage->hide();
        return;
    }

    m_projectTitle->setText(textFromStd(project->title));
    m_projectDescription->setText(textFromStd(project->description));
    m_projectMeta->setText(
        QStringLiteral("来源：%1 · %2 · %3 次下载")
            .arg(providerDisplayName(project->provider),
                 kindDisplayName(project->kind),
                 QLocale().toString(static_cast<qulonglong>(project->downloads))));
    m_filterLabel->setText(appliedFilterText());
    m_versionsTitle->setText(
        QStringLiteral("版本列表 · %1").arg(textFromStd(project->title)));
    m_openProjectPage->setVisible(!project->pageUrl.empty());
}

void ContentMarketPage::updateVersions()
{
    const QSignalBlocker blocker(m_versions);
    m_versions->clear();
    for (const core::ContentVersion& version : m_snapshot.versions) {
        QString title = textFromStd(version.name);
        const QString number = textFromStd(version.number);
        if (title.isEmpty()) {
            title = number;
        } else if (!number.isEmpty() && number != title) {
            title += QStringLiteral(" · ") + number;
        }
        QStringList tags;
        if (!version.gameVersions.empty()) {
            QStringList versions;
            const std::size_t shown = std::min<std::size_t>(version.gameVersions.size(), 4);
            for (std::size_t i = 0; i < shown; ++i) {
                versions.append(textFromStd(version.gameVersions[i]));
            }
            if (version.gameVersions.size() > shown) {
                versions.append(QStringLiteral("等 %1 个版本").arg(version.gameVersions.size()));
            }
            tags.append(QStringLiteral("MC %1").arg(versions.join(QStringLiteral(", "))));
        }
        if (!version.loaders.empty()) {
            QStringList loaders;
            for (const std::string& value : version.loaders) {
                loaders.append(loaderText(value));
            }
            tags.append(loaders.join(QStringLiteral(" / ")));
        }
        if (!version.releaseType.empty()) {
            tags.append(releaseTypeText(version.releaseType));
        }
        const QString detail = tags.isEmpty() ? QString() : tags.join(QStringLiteral(" · "));
        auto* item = new QListWidgetItem(
            detail.isEmpty() ? title : title + QLatin1Char('\n') + detail,
            m_versions);
        item->setData(Qt::UserRole, textFromStd(version.id));
        item->setSizeHint(QSize(0, 46));
    }

    bool selectionFound = false;
    for (int row = 0; row < m_versions->count(); ++row) {
        if (m_versions->item(row)->data(Qt::UserRole).toString() == m_selectedVersionId) {
            m_versions->setCurrentRow(row);
            selectionFound = true;
            break;
        }
    }
    if (!selectionFound && m_snapshot.phase != application::ContentPhase::Downloading
        && m_snapshot.phase != application::ContentPhase::Cancelling) {
        m_selectedVersionId.clear();
        m_versions->setCurrentRow(-1);
    }
    updateDependency();
    updateVersionLinkBox();
}

void ContentMarketPage::updateDependency()
{
    const core::ContentVersion* version = selectedVersion();
    if (!version) {
        if (m_snapshot.phase == application::ContentPhase::LoadingVersions) {
            m_dependency->setText(QStringLiteral("正在加载版本…"));
        } else {
            m_dependency->setText(
                m_snapshot.versions.empty()
                    ? QStringLiteral("选择项目后加载版本；下载前会显示前置模组要求。")
                    : QStringLiteral("选择一个版本后显示前置模组要求与下载链接。"));
        }
        return;
    }

    QStringList required;
    for (const core::ContentDependency& dependency : version->dependencies) {
        if (dependency.type != "required") {
            continue;
        }
        const QString projectId = textFromStd(dependency.projectId);
        const QString versionId = textFromStd(dependency.versionId);
        if (!projectId.isEmpty() && !versionId.isEmpty()) {
            required.append(QStringLiteral("模组 %1 · 版本 %2").arg(projectId, versionId));
        } else if (!projectId.isEmpty()) {
            required.append(QStringLiteral("模组 %1").arg(projectId));
        }
    }
    if (required.isEmpty()) {
        m_dependency->setText(QStringLiteral("该版本无需额外前置模组；启动器不会自动下载前置。"));
    } else {
        m_dependency->setText(
            QStringLiteral("前置模组：%1。启动器不会自动下载前置。")
                .arg(required.join(QStringLiteral("；"))));
    }
}

void ContentMarketPage::updateVersionLinkBox()
{
    const core::ContentVersion* version = selectedVersion();
    if (!version) {
        m_versionLinkBox->hide();
        m_versionDownloadLink->clear();
        return;
    }
    QString url = textFromStd(version->downloadUrl);
    std::string fileName;
    if (const auto file = core::contentDownloadFile(*version, m_snapshot.query)) {
        if (url.isEmpty()) {
            url = textFromStd(file->download.url);
        }
        fileName = file->name;
    }
    if (url.isEmpty() && !version->pageUrl.empty()) {
        url = textFromStd(version->pageUrl);
    }
    if (url.isEmpty()) {
        m_versionLinkBox->hide();
        return;
    }
    m_versionLinkBadge->setText(QStringLiteral("下载链接 · %1")
                                    .arg(linkKindDisplayName(version->linkKind, fileName)));
    m_versionDownloadLink->setText(url);
    m_versionDownloadLink->setCursorPosition(0);
    m_versionLinkBox->show();
}

void ContentMarketPage::updatePopularState()
{
    const bool busy = m_popularSnapshot.phase == application::PopularModpacksPhase::Loading
        || m_popularSnapshot.phase == application::PopularModpacksPhase::Downloading
        || m_popularSnapshot.phase == application::PopularModpacksPhase::Cancelling;
    const bool fileBusy = m_popularSnapshot.phase == application::PopularModpacksPhase::Downloading
        || m_popularSnapshot.phase == application::PopularModpacksPhase::Cancelling;
    const bool hasController = m_popularController != nullptr;

    m_popularProvider->setEnabled(hasController && !fileBusy);
    m_popularGameVersion->setEnabled(hasController && !fileBusy);
    m_popularLoader->setEnabled(hasController && !fileBusy);
    m_popularRefresh->setEnabled(hasController && !busy);
    m_popularResults->setEnabled(hasController && !busy && !m_popularSnapshot.packs.empty());

    if (m_popularSnapshot.phase == application::PopularModpacksPhase::Loading) {
        m_popularStatusStrip->setText(
            QStringLiteral("正在从多个市场自动获取热门整合包与下载链接…"));
    } else if (!m_popularSnapshot.statuses.empty()) {
        QStringList parts;
        for (const auto& status : m_popularSnapshot.statuses) {
            parts.append(shortProviderStatus(status));
        }
        m_popularStatusStrip->setText(QStringLiteral("市场状态：%1").arg(parts.join(QStringLiteral(" · "))));
    } else {
        m_popularStatusStrip->setText(
            QStringLiteral("自动聚合 Modrinth、FTB、Technic（及已配密钥时的 CurseForge）热门整合包。"));
    }
}

void ContentMarketPage::updatePopularResults()
{
    const int count = static_cast<int>(m_popularSnapshot.packs.size());
    if (m_popularSnapshot.phase == application::PopularModpacksPhase::Loading) {
        m_popularSummary->setText(QStringLiteral("正在并发拉取热门整合包…"));
    } else if (count > 0) {
        m_popularSummary->setText(QStringLiteral("已自动获取 %1 个热门整合包（按热度排序）").arg(count));
    } else if (m_popularSnapshot.phase == application::PopularModpacksPhase::Ready) {
        m_popularSummary->setText(QStringLiteral("当前筛选条件下暂无热门整合包，可放宽条件后刷新。"));
    } else if (m_popularSnapshot.phase == application::PopularModpacksPhase::Idle) {
        m_popularSummary->setText(QStringLiteral("等待获取热门整合包。"));
    } else {
        m_popularSummary->setText(QStringLiteral("暂时没有热门整合包数据。"));
    }

    const QSignalBlocker blocker(m_popularResults);
    m_popularResults->clear();
    const bool hasSelected = m_popularSnapshot.selectedPack.has_value();
    const auto selectedProvider = hasSelected
        ? m_popularSnapshot.selectedPack->provider
        : core::ContentProvider::Modrinth;
    const QString selectedId = hasSelected ? textFromStd(m_popularSnapshot.selectedPack->id) : QString();

    for (int i = 0; i < count; ++i) {
        const core::PopularModpack& pack = m_popularSnapshot.packs[static_cast<std::size_t>(i)];
        const QString title = QStringLiteral("#%1 %2").arg(i + 1).arg(textFromStd(pack.title));
        QStringList meta;
        meta.append(providerDisplayName(pack.provider));
        meta.append(QStringLiteral("%1 热度").arg(QLocale().toString(static_cast<qulonglong>(pack.downloads))));
        if (!pack.gameVersions.empty()) {
            meta.append(QStringLiteral("MC %1").arg(textFromStd(pack.gameVersions.front())));
        }
        auto* item = new QListWidgetItem(title + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")), m_popularResults);
        item->setData(Qt::UserRole, textFromStd(pack.id));
        item->setData(Qt::UserRole + 1, static_cast<int>(pack.provider));
        item->setToolTip(textFromStd(pack.description));
        item->setSizeHint(QSize(0, 52));
        if (hasSelected && pack.provider == selectedProvider && textFromStd(pack.id) == selectedId) {
            m_popularResults->setCurrentItem(item);
        }
    }
}

void ContentMarketPage::updatePopularDetail()
{
    const core::PopularModpack* pack = m_popularSnapshot.selectedPack
        ? &m_popularSnapshot.selectedPack.value()
        : nullptr;
    if (!pack) {
        m_popularTitle->setText(QStringLiteral("热门整合包详情"));
        m_popularDescription->setText(
            QStringLiteral("点击“刷新热门”或从左侧列表选择整合包，查看自动解析的下载链接与版本信息。"));
        m_popularMeta->clear();
        m_popularLinkBox->hide();
        m_popularImportPack->hide();
        return;
    }

    m_popularTitle->setText(textFromStd(pack->title));
    m_popularDescription->setText(
        pack->description.empty() ? QStringLiteral("暂无简介。") : textFromStd(pack->description));

    QStringList metaParts;
    metaParts.append(QStringLiteral("来源：%1").arg(providerDisplayName(pack->provider)));
    metaParts.append(QStringLiteral("%1 次下载/安装").arg(QLocale().toString(static_cast<qulonglong>(pack->downloads))));
    if (!pack->versionName.empty()) {
        metaParts.append(QStringLiteral("最新 %1").arg(textFromStd(pack->versionName)));
    }
    if (!pack->gameVersions.empty()) {
        QStringList mc;
        const std::size_t shown = std::min<std::size_t>(pack->gameVersions.size(), 3);
        for (std::size_t i = 0; i < shown; ++i) {
            mc.append(textFromStd(pack->gameVersions[i]));
        }
        metaParts.append(QStringLiteral("MC %1").arg(mc.join(QStringLiteral(", "))));
    }
    if (!pack->loaders.empty()) {
        QStringList loaders;
        for (const std::string& l : pack->loaders) {
            loaders.append(loaderText(l));
        }
        metaParts.append(loaders.join(QStringLiteral(" / ")));
    }
    m_popularMeta->setText(metaParts.join(QStringLiteral(" · ")));

    QString badge = QStringLiteral("自动获取的下载链接 · %1")
                        .arg(linkKindDisplayName(pack->linkKind, pack->fileName));
    if (!pack->fileName.empty()) {
        badge += QStringLiteral(" · ") + textFromStd(pack->fileName);
    }
    if (pack->fileSize > 0) {
        badge += QStringLiteral(" (%1)").arg(copy::formatBytes(static_cast<qint64>(pack->fileSize)));
    }
    m_popularLinkBadge->setText(badge);
    m_popularDownloadUrl->setText(textFromStd(pack->downloadUrl));
    m_popularDownloadUrl->setCursorPosition(0);
    m_popularOpenPage->setVisible(!pack->pageUrl.empty());
    m_popularLinkBox->show();

    const bool canImport = m_modpackImportAvailable
        && m_popularSnapshot.phase == application::PopularModpacksPhase::Downloaded
        && !m_popularSnapshot.downloadPath.isEmpty()
        && pack->importSupported;
    m_popularImportPack->setVisible(canImport);
}

void ContentMarketPage::updateActionBar()
{
    if (m_viewMode == ViewMode::PopularModpacks && m_popularController) {
        const auto phase = m_popularSnapshot.phase;
        const core::PopularModpack* pack = m_popularSnapshot.selectedPack
            ? &m_popularSnapshot.selectedPack.value()
            : nullptr;
        const bool busy = phase == application::PopularModpacksPhase::Loading
            || phase == application::PopularModpacksPhase::Downloading
            || phase == application::PopularModpacksPhase::Cancelling;

        QString title;
        QString note;
        QString status;
        switch (phase) {
        case application::PopularModpacksPhase::Idle:
            title = QStringLiteral("热门整合包");
            note = QStringLiteral("自动从多个市场获取热门整合包与下载链接。");
            status = QStringLiteral("点击“刷新热门”自动获取热门整合包。");
            break;
        case application::PopularModpacksPhase::Loading:
            title = QStringLiteral("正在获取热门整合包");
            note = QStringLiteral("正在并发查询 Modrinth、FTB、Technic 等市场并解析下载链接。");
            status = QStringLiteral("正在获取热门整合包与下载链接…");
            break;
        case application::PopularModpacksPhase::Ready:
            title = pack ? textFromStd(pack->title) : QStringLiteral("热门整合包已就绪");
            note = (pack && pack->directDownloadSupported)
                ? QStringLiteral("支持直接校验下载；也可复制或打开下载链接。")
                : QStringLiteral("已解析下载链接，可直接复制或在浏览器打开。");
            status = pack
                ? (pack->directDownloadSupported
                       ? QStringLiteral("点击“下载整合包”保存到本地校验目录，或直接复制上方下载链接。")
                       : QStringLiteral("该市场提供外部/清单下载链接，请复制链接或在浏览器中打开。"))
                : QStringLiteral("从左侧选择一个热门整合包查看下载链接。");
            break;
        case application::PopularModpacksPhase::Downloading:
            title = QStringLiteral("正在下载整合包");
            note = QStringLiteral("正在下载并校验整合包文件，完成前请保持启动器打开。");
            status = QStringLiteral("正在下载并校验整合包…");
            break;
        case application::PopularModpacksPhase::Cancelling:
            title = QStringLiteral("正在取消");
            note = QStringLiteral("正在等待当前任务确认取消。");
            status = QStringLiteral("正在取消…");
            break;
        case application::PopularModpacksPhase::Downloaded:
            title = QStringLiteral("整合包下载完成");
            note = (pack && pack->importSupported && m_modpackImportAvailable)
                ? QStringLiteral("文件已校验保存，可点击“一键导入此整合包”创建独立实例，游戏仍需手动启动。")
                : QStringLiteral("文件已保存；不会自动修改当前游戏。");
            status = m_popularSnapshot.reused
                ? QStringLiteral("已下载并复用本地校验文件：%1").arg(m_popularSnapshot.downloadPath)
                : QStringLiteral("已下载：%1").arg(m_popularSnapshot.downloadPath);
            break;
        case application::PopularModpacksPhase::Cancelled:
            title = QStringLiteral("已取消操作");
            note = QStringLiteral("没有修改当前游戏，可以重新获取或下载。");
            status = QStringLiteral("操作已取消。");
            break;
        case application::PopularModpacksPhase::Failed:
            title = QStringLiteral("获取或下载未完成");
            note = errorText(m_popularSnapshot.error,
                             pack ? pack->provider : m_popularSnapshot.query.provider.value_or(core::ContentProvider::Modrinth));
            status = QStringLiteral("操作未完成。");
            break;
        }
        m_actionBar->setTitle(title);
        m_actionBar->setNote(note);
        m_popularStatus->setText(status);
        m_popularStatus->setToolTip(m_popularSnapshot.downloadPath);

        if (pack && !busy) {
            if (pack->directDownloadSupported) {
                QString primary = QStringLiteral("下载整合包");
                if (phase == application::PopularModpacksPhase::Failed) {
                    primary = QStringLiteral("重试下载");
                } else if (phase == application::PopularModpacksPhase::Cancelled) {
                    primary = QStringLiteral("重新下载");
                } else if (phase == application::PopularModpacksPhase::Downloaded) {
                    primary = QStringLiteral("再次下载");
                }
                m_actionBar->setPrimary(primary, true, QStringLiteral("下载并校验整合包文件，不会修改当前游戏。"));
            } else {
                m_actionBar->setPrimary(QStringLiteral("复制下载链接"), true,
                                        QStringLiteral("将自动解析的下载链接复制到剪贴板。"));
            }
            m_actionBar->setPrimaryVisible(true);
        } else {
            m_actionBar->setPrimary(QString(), false, {});
            m_actionBar->setPrimaryVisible(false);
        }

        if (phase == application::PopularModpacksPhase::Loading
            || phase == application::PopularModpacksPhase::Downloading) {
            m_actionBar->setSecondary(
                phase == application::PopularModpacksPhase::Loading ? QStringLiteral("取消获取") : QStringLiteral("取消下载"),
                true, true, QStringLiteral("取消当前任务。"), true);
        } else if (phase == application::PopularModpacksPhase::Cancelling) {
            m_actionBar->setSecondary(QStringLiteral("正在取消…"), true, false,
                                      QStringLiteral("等待任务确认取消。"), true);
        } else if (phase == application::PopularModpacksPhase::Downloaded && !m_popularSnapshot.downloadPath.isEmpty()) {
            m_actionBar->setSecondary(QStringLiteral("打开下载文件夹"), true, true,
                                      QStringLiteral("打开保存整合包文件的文件夹。"), false);
        } else if (pack && !pack->directDownloadSupported && !pack->downloadUrl.empty()) {
            m_actionBar->setSecondary(QStringLiteral("浏览器打开链接"), true, true,
                                      QStringLiteral("在默认浏览器中打开此下载链接。"), false);
        } else {
            m_actionBar->setSecondary(QString(), false, false, {});
        }
        m_actionBar->setErrorState(m_popularSnapshot.error != application::ContentError::None);
        return;
    }

    // Search view action bar
    const auto phase = m_snapshot.phase;
    const core::ContentVersion* version = selectedVersion();
    const bool busy = phase == application::ContentPhase::Searching
        || phase == application::ContentPhase::LoadingVersions
        || phase == application::ContentPhase::Downloading
        || phase == application::ContentPhase::Cancelling;
    const QString provider = providerDisplayName(m_snapshot.query.provider);
    const bool directDownloadable = version != nullptr
        && core::contentDownloadFile(*version, m_snapshot.query).has_value();

    QString title;
    QString note;
    QString status;
    switch (phase) {
    case application::ContentPhase::Idle:
        title = QStringLiteral("模组市场");
        note = QStringLiteral("支持 Modrinth、CurseForge、Hangar、FTB 与 Technic，下载只会保存文件。");
        status = QStringLiteral("选择市场并输入条件后点击“搜索”。");
        break;
    case application::ContentPhase::Searching:
        title = QStringLiteral("正在搜索");
        note = QStringLiteral("正在从 %1 获取搜索结果。").arg(provider);
        status = QStringLiteral("正在搜索…");
        break;
    case application::ContentPhase::LoadingVersions:
        title = QStringLiteral("正在加载版本");
        note = QStringLiteral("正在获取所选项目的版本列表与下载链接。");
        status = QStringLiteral("正在加载版本…");
        break;
    case application::ContentPhase::Ready:
        title = version ? QStringLiteral("已选择版本") : QStringLiteral("选择版本以下载");
        note = directDownloadable
            ? QStringLiteral("下载只保存文件；安装前请确认加载器与游戏版本匹配。")
            : QStringLiteral("可复制或打开当前版本的官方下载/清单链接。");
        status = version
            ? (directDownloadable
                   ? QStringLiteral("点击“下载文件”开始下载。")
                   : QStringLiteral("该版本提供外部或清单链接，可复制链接或在浏览器中打开。"))
            : QStringLiteral("选择一个项目，再选择要下载的版本。");
        break;
    case application::ContentPhase::Downloading:
        title = QStringLiteral("正在下载");
        note = QStringLiteral("正在下载并校验所选文件，完成前请保持启动器打开。");
        status = QStringLiteral("正在下载并校验…");
        break;
    case application::ContentPhase::Cancelling:
        title = QStringLiteral("正在取消下载");
        note = QStringLiteral("正在等待下载任务确认取消。");
        status = QStringLiteral("正在取消…");
        break;
    case application::ContentPhase::Downloaded:
        title = QStringLiteral("下载完成");
        note = QStringLiteral("文件已保存；不会自动安装或修改当前游戏。");
        if (m_snapshot.downloadPath.isEmpty()) {
            status = QStringLiteral("下载完成，文件已保存。");
        } else {
            status = m_snapshot.reused
                ? QStringLiteral("已下载并复用本地校验文件：%1").arg(m_snapshot.downloadPath)
                : QStringLiteral("已下载：%1").arg(m_snapshot.downloadPath);
        }
        break;
    case application::ContentPhase::Cancelled:
        title = QStringLiteral("已取消下载");
        note = QStringLiteral("没有修改当前游戏，可以重新选择版本下载。");
        status = QStringLiteral("下载已取消。");
        break;
    case application::ContentPhase::Failed:
        title = QStringLiteral("操作未完成");
        note = errorText(m_snapshot.error, m_snapshot.query.provider)
            + QStringLiteral(" 没有修改当前游戏；可以调整条件或稍后重试。");
        status = QStringLiteral("操作未完成。");
        break;
    }
    m_actionBar->setTitle(title);
    m_actionBar->setNote(note);
    m_status->setText(status);
    m_status->setToolTip(m_snapshot.downloadPath);

    const bool canImportMrpack = m_modpackImportAvailable
        && phase == application::ContentPhase::Downloaded
        && m_snapshot.query.provider == core::ContentProvider::Modrinth
        && m_snapshot.query.kind == core::ContentKind::Modpack
        && m_snapshot.downloadPath.endsWith(QStringLiteral(".mrpack"), Qt::CaseInsensitive);
    m_importDownloaded->setVisible(canImportMrpack);

    const bool canDownload = m_controller != nullptr && version != nullptr && !busy;
    if (canDownload && directDownloadable) {
        QString primary = QStringLiteral("下载文件");
        if (phase == application::ContentPhase::Failed) {
            primary = QStringLiteral("重试下载");
        } else if (phase == application::ContentPhase::Cancelled) {
            primary = QStringLiteral("重新下载");
        } else if (phase == application::ContentPhase::Downloaded) {
            primary = QStringLiteral("再次下载");
        }
        m_actionBar->setPrimary(primary, true,
                                QStringLiteral("下载所选版本的文件；不会修改当前游戏。"));
        m_actionBar->setPrimaryVisible(true);
    } else if (canDownload && !m_versionDownloadLink->text().isEmpty()) {
        m_actionBar->setPrimary(QStringLiteral("复制下载链接"), true,
                                QStringLiteral("复制所选版本的下载或清单链接。"));
        m_actionBar->setPrimaryVisible(true);
    } else {
        m_actionBar->setPrimary(QString(), false, {});
        m_actionBar->setPrimaryVisible(false);
    }

    if (phase == application::ContentPhase::Downloading) {
        m_actionBar->setSecondary(
            QStringLiteral("取消下载"), true, true,
            QStringLiteral("取消当前下载；已校验的缓存文件会保留。"), true);
    } else if (phase == application::ContentPhase::Cancelling) {
        m_actionBar->setSecondary(
            QStringLiteral("正在取消…"), true, false,
            QStringLiteral("等待当前下载任务确认取消。"), true);
    } else if (phase == application::ContentPhase::Downloaded
               && !m_snapshot.downloadPath.isEmpty()) {
        m_actionBar->setSecondary(
            QStringLiteral("打开下载文件夹"), true, true,
            QStringLiteral("打开保存本次下载文件的文件夹。"), false);
    } else if (canDownload && !directDownloadable && !m_versionDownloadLink->text().isEmpty()) {
        m_actionBar->setSecondary(
            QStringLiteral("浏览器打开链接"), true, true,
            QStringLiteral("在浏览器中打开此下载链接。"), false);
    } else {
        m_actionBar->setSecondary(QString(), false, false, {});
    }
    m_actionBar->setErrorState(m_snapshot.error != application::ContentError::None);
}

void ContentMarketPage::handlePrimary()
{
    if (m_viewMode == ViewMode::PopularModpacks && m_popularController) {
        if (!m_popularSnapshot.selectedPack) {
            return;
        }
        if (m_popularSnapshot.selectedPack->directDownloadSupported) {
            m_popularController->downloadSelected();
        } else {
            copyToClipboard(m_popularDownloadUrl->text(), m_popularCopyLink, QStringLiteral("复制下载链接"));
        }
        return;
    }

    const core::ContentVersion* version = selectedVersion();
    if (!m_controller || !version) {
        return;
    }
    if (core::contentDownloadFile(*version, m_snapshot.query).has_value()) {
        m_controller->download(textFromStd(version->id));
    } else if (!m_versionDownloadLink->text().isEmpty()) {
        copyToClipboard(m_versionDownloadLink->text(), m_versionCopyLink, QStringLiteral("复制链接"));
    }
}

void ContentMarketPage::handleSecondary()
{
    if (m_viewMode == ViewMode::PopularModpacks && m_popularController) {
        if (m_popularSnapshot.phase == application::PopularModpacksPhase::Loading
            || m_popularSnapshot.phase == application::PopularModpacksPhase::Downloading) {
            m_popularController->cancel(m_popularSnapshot.taskId);
            return;
        }
        if (m_popularSnapshot.phase == application::PopularModpacksPhase::Downloaded
            && !m_popularSnapshot.downloadPath.isEmpty()) {
            emit openDownloadFolderRequested(m_popularSnapshot.downloadPath);
            return;
        }
        if (m_popularSnapshot.selectedPack && !m_popularSnapshot.selectedPack->downloadUrl.empty()) {
            emit openExternalUrlRequested(textFromStd(m_popularSnapshot.selectedPack->downloadUrl));
        }
        return;
    }

    if (m_snapshot.phase == application::ContentPhase::Downloading) {
        if (m_controller) {
            m_controller->cancel(m_snapshot.taskId);
        }
        return;
    }
    if (m_snapshot.phase == application::ContentPhase::Downloaded
        && !m_snapshot.downloadPath.isEmpty()) {
        emit openDownloadFolderRequested(m_snapshot.downloadPath);
        return;
    }
    if (!m_versionDownloadLink->text().isEmpty()) {
        emit openExternalUrlRequested(m_versionDownloadLink->text());
    }
}

} // namespace hustmcl::ui
