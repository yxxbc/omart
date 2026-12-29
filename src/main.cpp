#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSet>
#include <QTimer>

#include <cstdio>
#include <sys/resource.h>

#include "rss.h"

#include "catalogmodel.h"
#include "http.h"
#include "installed.h"
#include "installer.h"
#include "registry.h"
#include "registryclient.h"
#include "settings.h"
#include "theme.h"
#include "updateservice.h"
#include "verifier.h"

namespace {

int g_verifyFails = 0;

void checkValue(const char *name, const QVariant &got, const QVariant &want)
{
    // QVariant 比较覆盖 int / bool / QString / QStringList，验证路径只用到这几种。
    const bool ok = (got == want);
    if (!ok)
        ++g_verifyFails;
    fprintf(stdout, "%s %s: got=%s want=%s\n", ok ? "PASS" : "FAIL", name,
            qPrintable(got.toString()), qPrintable(want.toString()));
}

// --verify：不开界面跑目录索引的正确性检查（总数、搜索、分面、排序、get()/data() 一致性）。
int runVerify(CatalogModel &catalog)
{
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(50);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (catalog.total() > 0 || (!catalog.loading() && !catalog.error().isEmpty()))
            loop.quit();
    });
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start();
    timeout.start(60000);
    if (catalog.total() == 0 && catalog.loading())
        loop.exec();

    fprintf(stdout, "index: %s\n", qPrintable(catalog.dbPath()));
    checkValue("total", catalog.total(), 6291);
    if (catalog.total() == 0) {
        fprintf(stdout, "FAIL catalog has no data (%s)\n", qPrintable(catalog.error()));
        return 1;
    }

    // 分面
    const QVariantList cats = catalog.categories();
    const QVariantList kinds = catalog.kinds();
    checkValue("categories size", int(cats.size()), 15);
    checkValue("categories[0].value", cats.value(0).toMap().value("value"), QStringLiteral("Widgets"));
    checkValue("categories[0].count", cats.value(0).toMap().value("count").toInt(), 1632);
    checkValue("kinds size", int(kinds.size()), 9);
    checkValue("kinds[0].value", kinds.value(0).toMap().value("value"), QStringLiteral("Bar widget"));
    checkValue("kinds[0].count", kinds.value(0).toMap().value("count").toInt(), 5210);

    // 默认视图（relevance，无搜索词）= 按星标排；抽查跨页的行。
    checkValue("default row 0", catalog.get(0).value("id"), QStringLiteral("io.github.letsfg.flights"));
    checkValue("default row 0 stars", catalog.get(0).value("stars").toInt(), 2356);
    // 预览图是相对路径，get()/data() 要给完整 URL（旧行为）
    {
        const QVariantMap top = catalog.get(0);
        const QModelIndex topIdx = catalog.index(0, 0);
        checkValue("row0.thumbnail", top.value("thumbnail"),
                   QStringLiteral("https://plugins.omarchy.org/assets/img/plugins/6-letsfg-letsfg-card.webp"));
        checkValue("row0.detailImage", top.value("detailImage"),
                   QStringLiteral("https://plugins.omarchy.org/assets/img/plugins/6-letsfg-letsfg-detail.webp"));
        checkValue("row0 data(thumbnail)", catalog.data(topIdx, CatalogModel::ThumbRole), top.value("thumbnail"));
        checkValue("row0 data(detailImage)", catalog.data(topIdx, CatalogModel::DetailRole), top.value("detailImage"));
    }
    checkValue("default row 1", catalog.get(1).value("id"), QStringLiteral("akitaonrails.ai-usagebar"));
    checkValue("default row 3", catalog.get(3).value("id"), QStringLiteral("omamail"));
    checkValue("default row 127 (page 0 last)", catalog.get(127).value("id"), QStringLiteral("lumania.island"));
    checkValue("default row 128 (page 1 first)", catalog.get(128).value("id"), QStringLiteral("crmne.todoist"));
    checkValue("default row 255", catalog.get(255).value("id"), QStringLiteral("io.github.mtolhuys.sidecar"));
    checkValue("default row 300", catalog.get(300).value("id"), QStringLiteral("io.github.bmaltais.startappimage"));
    checkValue("default row 5000", catalog.get(5000).value("id"), QStringLiteral("io.github.dookuss.omascope"));
    checkValue("default row 6290 (last)", catalog.get(6290).value("id"), QStringLiteral("herman.newswire-zh"));
    checkValue("get out of range", catalog.get(6291).isEmpty(), true);

    // 搜索 "weather"
    catalog.setSearch(QStringLiteral("weather"));
    checkValue("search weather count", catalog.count(), 107);
    checkValue("search weather rowCount", catalog.rowCount(), 107);
    checkValue("search weather top", catalog.get(0).value("id"), QStringLiteral("io.github.howdyitskyle.weathering"));
    checkValue("search weather row 2", catalog.get(2).value("id"), QStringLiteral("gdeyoung.weather"));

    // 搜索 "omamail"，逐字段对 get()/data()
    catalog.setSearch(QStringLiteral("omamail"));
    int row = -1;
    for (int i = 0; i < catalog.count(); ++i) {
        if (catalog.get(i).value("id").toString() == QLatin1String("omamail")) {
            row = i;
            break;
        }
    }
    checkValue("find omamail", row >= 0, true);
    if (row >= 0) {
        const QVariantMap m = catalog.get(row);
        checkValue("omamail.id", m.value("id"), QStringLiteral("omamail"));
        checkValue("omamail.slug", m.value("slug"), QStringLiteral("omamail"));
        checkValue("omamail.name", m.value("name"), QStringLiteral("Omamail"));
        checkValue("omamail.author", m.value("author"), QStringLiteral("huacnlee"));
        checkValue("omamail.version", m.value("version"), QStringLiteral("0.15.3"));
        checkValue("omamail.category", m.value("category"), QStringLiteral("Productivity"));
        checkValue("omamail.kind", m.value("kind"), QStringLiteral("Bar widget"));
        checkValue("omamail.stars", m.value("stars").toInt(), 391);
        checkValue("omamail.installable", m.value("installable").toBool(), true);
        checkValue("omamail.license", m.value("license"), QStringLiteral("MIT"));
        checkValue("omamail.repo", m.value("repo"), QStringLiteral("https://github.com/huacnlee/omamail"));
        checkValue("omamail.verification", m.value("verification"), QStringLiteral("unverified"));
        checkValue("omamail.initials", m.value("initials"), QStringLiteral("O"));
        checkValue("omamail.installCommand", m.value("installCommand"),
                   QStringLiteral("omarchy plugin add https://github.com/huacnlee/omamail.git --enable"));
        checkValue("omamail.tags type", m.value("tags").typeId() == QMetaType::QStringList, true);
        checkValue("omamail.tags", m.value("tags").toStringList().join(QLatin1Char(',')), QStringLiteral("quickshell,bar"));
        checkValue("omamail.source", m.value("source"), QStringLiteral("catalog"));
        checkValue("omamail.status", m.value("status"), QStringLiteral("Available"));
        checkValue("omamail.builtin", m.value("builtin").toBool(), false);
        checkValue("omamail.updatedAt", m.value("updatedAt"), QStringLiteral("2026-12-28T07:09:44Z"));
        checkValue("omamail.pageUrl", m.value("pageUrl"), QStringLiteral("https://plugins.omarchy.org/plugin.html?id=omamail"));
        // 这个条目本身没有预览图：保持旧行为，空字符串而不是拼前缀
        checkValue("omamail.thumbnail", m.value("thumbnail"), QString());
        checkValue("omamail.detailImage", m.value("detailImage"), QString());

        const QModelIndex idx = catalog.index(row, 0);
        checkValue("data(id)", catalog.data(idx, CatalogModel::IdRole), m.value("id"));
        checkValue("data(slug)", catalog.data(idx, CatalogModel::SlugRole), m.value("slug"));
        checkValue("data(name)", catalog.data(idx, CatalogModel::NameRole), m.value("name"));
        checkValue("data(summary)", catalog.data(idx, CatalogModel::SummaryRole), m.value("summary"));
        checkValue("data(author)", catalog.data(idx, CatalogModel::AuthorRole), m.value("author"));
        checkValue("data(version)", catalog.data(idx, CatalogModel::VersionRole), m.value("version"));
        checkValue("data(category)", catalog.data(idx, CatalogModel::CategoryRole), m.value("category"));
        checkValue("data(kind)", catalog.data(idx, CatalogModel::KindRole), m.value("kind"));
        checkValue("data(tags)", catalog.data(idx, CatalogModel::TagsRole).toStringList().join(QLatin1Char(',')),
                   m.value("tags").toStringList().join(QLatin1Char(',')));
        checkValue("data(stars)", catalog.data(idx, CatalogModel::StarsRole), m.value("stars"));
        checkValue("data(downloads)", catalog.data(idx, CatalogModel::DownloadsRole), 0);
        checkValue("data(rating)", catalog.data(idx, CatalogModel::RatingRole), 0.0);
        checkValue("data(installable)", catalog.data(idx, CatalogModel::InstallableRole), m.value("installable"));
        checkValue("data(installed)", catalog.data(idx, CatalogModel::InstalledRole), m.value("installed"));
        checkValue("data(thumbnail)", catalog.data(idx, CatalogModel::ThumbRole), m.value("thumbnail"));
        checkValue("data(detailImage)", catalog.data(idx, CatalogModel::DetailRole), m.value("detailImage"));
        checkValue("data(verification)", catalog.data(idx, CatalogModel::VerificationRole), m.value("verification"));
        checkValue("data(initials)", catalog.data(idx, CatalogModel::InitialsRole), m.value("initials"));
        checkValue("data(pageUrl)", catalog.data(idx, CatalogModel::PageUrlRole), m.value("pageUrl"));
        checkValue("data(repo)", catalog.data(idx, CatalogModel::RepoRole), m.value("repo"));
        checkValue("data(installCommand)", catalog.data(idx, CatalogModel::InstallCommandRole), m.value("installCommand"));
        checkValue("data(installNote)", catalog.data(idx, CatalogModel::InstallNoteRole), m.value("installNote"));
    }

    // 筛选
    catalog.setSearch(QString());
    catalog.setCategory(QStringLiteral("Widgets"));
    checkValue("category=Widgets count", catalog.count(), 1632);
    catalog.setCategory(QString());
    catalog.setKind(QStringLiteral("Bar widget"));
    checkValue("kind=Bar widget count", catalog.count(), 5210);
    catalog.setKind(QString());

    // 排序
    catalog.setSort(QStringLiteral("stars"));
    checkValue("sort stars row 0", catalog.get(0).value("id"), QStringLiteral("io.github.letsfg.flights"));
    checkValue("sort stars row 1", catalog.get(1).value("id"), QStringLiteral("akitaonrails.ai-usagebar"));
    catalog.setSort(QStringLiteral("name"));
    checkValue("sort name row 0", catalog.get(0).value("id"), QStringLiteral("io.github.ivozzz.devnull"));
    checkValue("sort name row 1", catalog.get(1).value("id"), QStringLiteral("darkosxl.printer"));
    catalog.setSort(QStringLiteral("newest"));
    checkValue("sort newest row 0", catalog.get(0).value("id"), QStringLiteral("f1uxionf1uent.deepseek-peak"));
    catalog.setSort(QStringLiteral("updated"));
    checkValue("sort updated row 0", catalog.get(0).value("id"), QStringLiteral("miguel.cyberghost"));
    catalog.setSort(QStringLiteral("relevance"));
    checkValue("sort relevance (no query) row 0", catalog.get(0).value("id"), QStringLiteral("io.github.letsfg.flights"));

    // onlyInstalled
    catalog.setInstalled(QSet<QString>{"omamail"});
    catalog.setOnlyInstalled(true);
    catalog.setSearch(QStringLiteral("omamail"));
    checkValue("onlyInstalled + search omamail count", catalog.count(), 1);
    checkValue("onlyInstalled row installed", catalog.get(0).value("installed").toBool(), true);
    checkValue("onlyInstalled data installed",
               catalog.data(catalog.index(0, 0), CatalogModel::InstalledRole).toBool(), true);
    catalog.setOnlyInstalled(false);
    catalog.setSearch(QString());
    catalog.setInstalled(QSet<QString>());
    checkValue("installed flag cleared", catalog.get(0).value("installed").toBool(), false);
    checkValue("count restored", catalog.count(), 6291);

    fprintf(stdout, "\n%s: %d failed check(s)\n", g_verifyFails == 0 ? "OK" : "FAILED", g_verifyFails);
    return g_verifyFails == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char *argv[])
{
    QElapsedTimer startup;
    startup.start();

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omart"));
    app.setDesktopFileName(QStringLiteral("omart"));
    app.setApplicationDisplayName(QStringLiteral("omart"));
    app.setApplicationVersion(QStringLiteral("0.3.0"));
    app.setOrganizationName(QStringLiteral("omart"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Native store for Omarchy plugins"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption shotOpt(QStringLiteral("shot"), QStringLiteral("Render the window to a PNG file and exit"), QStringLiteral("path"));
    QCommandLineOption shotDelayOpt(QStringLiteral("shot-delay"), QStringLiteral("Milliseconds to wait for data before the screenshot"), QStringLiteral("ms"), QStringLiteral("3000"));
    QCommandLineOption sourceOpt(QStringLiteral("source"), QStringLiteral("Initial source: catalog or registry"), QStringLiteral("source"), QStringLiteral("catalog"));
    QCommandLineOption queryOpt(QStringLiteral("query"), QStringLiteral("Initial search text"), QStringLiteral("text"));
    QCommandLineOption rowOpt(QStringLiteral("row"), QStringLiteral("Open the detail pane for row N (0-based) once loaded"), QStringLiteral("n"), QStringLiteral("-1"));
    QCommandLineOption checkOpt(QStringLiteral("check-registry"), QStringLiteral("Verify the signed registry data plane for publisher/name and exit"), QStringLiteral("slug"));
    QCommandLineOption baseOpt(QStringLiteral("registry-base"), QStringLiteral("Override the registry base URL"), QStringLiteral("url"));
    QCommandLineOption installOpt(QStringLiteral("install-registry"), QStringLiteral("Signed-install publisher/name headlessly and exit"), QStringLiteral("slug"));
    QCommandLineOption installVerOpt(QStringLiteral("install-version"), QStringLiteral("Version for --install-registry (default: latest)"), QStringLiteral("version"));
    QCommandLineOption benchOpt(QStringLiteral("bench"), QStringLiteral("Benchmark startup, catalog parse and filtering, then exit"));
    QCommandLineOption verifyOpt(QStringLiteral("verify"), QStringLiteral("Run catalog index correctness checks and exit"));
    verifyOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    // Hidden helpers for QA: open a dialog at startup, and non-GUI settings/update checks.
    QCommandLineOption dialogOpt(QStringLiteral("dialog"), QStringLiteral("Open a dialog at startup: settings or updates"), QStringLiteral("name"));
    QCommandLineOption setSettingOpt(QStringLiteral("set-setting"), QStringLiteral("Write a setting (key=value), then exit"), QStringLiteral("key=value"));
    QCommandLineOption appUpdateInfoOpt(QStringLiteral("app-update-info"), QStringLiteral("Print the app self-update state (install kind, latest, action) and exit"));
    QCommandLineOption applyAppUpdateOpt(QStringLiteral("apply-app-update"), QStringLiteral("Check and run the app self-update headlessly, then exit"));
    QCommandLineOption dumpSettingsOpt(QStringLiteral("dump-settings"), QStringLiteral("Print settings and data info as JSON, then exit"));
    QCommandLineOption checkUpdatesOpt(QStringLiteral("check-updates"), QStringLiteral("Run the update check headlessly, print JSON, then exit"));
    QCommandLineOption updateAllOpt(QStringLiteral("update-all"), QStringLiteral("Run the update check, then update every outdated plugin, print JSON"));
    QCommandLineOption resetIndexOpt(QStringLiteral("reset-index"), QStringLiteral("Reset the catalog index (like the Settings Data button), print JSON, then exit"));
    QCommandLineOption versionCompareOpt(QStringLiteral("version-compare"), QStringLiteral("Print whether version A is newer than B: A,B"), QStringLiteral("a,b"));
    dialogOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    setSettingOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    dumpSettingsOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    checkUpdatesOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    updateAllOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    resetIndexOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    versionCompareOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(shotOpt);
    parser.addOption(shotDelayOpt);
    parser.addOption(sourceOpt);
    parser.addOption(queryOpt);
    parser.addOption(rowOpt);
    parser.addOption(checkOpt);
    parser.addOption(baseOpt);
    parser.addOption(installOpt);
    parser.addOption(installVerOpt);
    parser.addOption(benchOpt);
    parser.addOption(verifyOpt);
    parser.addOption(dialogOpt);
    parser.addOption(setSettingOpt);
    parser.addOption(dumpSettingsOpt);
    parser.addOption(checkUpdatesOpt);
    parser.addOption(updateAllOpt);
    parser.addOption(resetIndexOpt);
    parser.addOption(versionCompareOpt);
    parser.addOption(appUpdateInfoOpt);
    parser.addOption(applyAppUpdateOpt);
    parser.process(app);

    if (parser.isSet(installOpt)) {
        const QStringList parts = parser.value(installOpt).split(QLatin1Char('/'));
        if (parts.size() != 2) {
            fprintf(stderr, "expected publisher/name\n");
            return 2;
        }
        RegistryClient client([](const QString &line) { fprintf(stdout, "%s\n", qPrintable(line)); });
        if (parser.isSet(baseOpt))
            client.setBaseUrl(parser.value(baseOpt));
        QString installedId, err;
        const bool ok = client.install(parts.at(0), parts.at(1), parser.value(installVerOpt), installedId, err);
        if (!ok) {
            fprintf(stderr, "FAIL: %s\n", qPrintable(err));
            return 1;
        }
        printf("OK installed %s\n", qPrintable(installedId));
        return 0;
    }

    if (parser.isSet(checkOpt)) {
        const QStringList parts = parser.value(checkOpt).split(QLatin1Char('/'));
        if (parts.size() != 2) {
            fprintf(stderr, "expected publisher/name\n");
            return 2;
        }
        RegistryClient client([](const QString &line) { fprintf(stdout, "%s\n", qPrintable(line)); });
        if (parser.isSet(baseOpt))
            client.setBaseUrl(parser.value(baseOpt));
        QString report, err;
        const bool ok = client.selfCheck(parts.at(0), parts.at(1), report, err);
        fputs(report.toUtf8().constData(), stdout);
        if (!ok) {
            fprintf(stderr, "FAIL: %s\n", qPrintable(err));
            return 1;
        }
        fputs("OK\n", stdout);
        return 0;
    }

    // 隐藏 helper：只比较两个版本号，不建窗口（验证 app 更新判断用）。
    if (parser.isSet(versionCompareOpt)) {
        const QString v = parser.value(versionCompareOpt);
        const int comma = v.indexOf(QLatin1Char(','));
        if (comma <= 0) {
            fprintf(stderr, "expected A,B\n");
            return 2;
        }
        const bool newer = UpdateService::versionIsNewer(v.left(comma), v.mid(comma + 1));
        printf("%s\n", newer ? "newer" : "not-newer");
        return 0;
    }

    // 隐藏 helper：写设置并退出（不起窗口）。
    if (parser.isSet(setSettingOpt)) {
        SettingsStore settings;
        const QStringList sets = parser.values(setSettingOpt);
        for (const QString &kv : sets) {
            const int eq = kv.indexOf(QLatin1Char('='));
            if (eq <= 0) {
                fprintf(stderr, "expected key=value\n");
                return 2;
            }
            const QString key = kv.left(eq).trimmed();
            const QString value = kv.mid(eq + 1);
            if (key == QLatin1String("registryBase"))
                settings.setRegistryBase(value);
            else if (key == QLatin1String("themeMode"))
                settings.setThemeMode(value);
            else if (key == QLatin1String("radiusOverride"))
                settings.setRadiusOverride(value.toInt());
            else if (key == QLatin1String("textSizeOverride"))
                settings.setTextSizeOverride(value.toInt());
            else if (key == QLatin1String("autoCheckUpdates")) {
                const QString b = value.trimmed().toLower();
                settings.setAutoCheckUpdates(b == QLatin1String("1") || b == QLatin1String("true")
                                             || b == QLatin1String("yes") || b == QLatin1String("on"));
            } else if (key == QLatin1String("appUpdateFeed"))
                settings.setAppUpdateFeed(value);
            else {
                fprintf(stderr, "unknown setting: %s\n", qPrintable(key));
                return 2;
            }
        }
        printf("OK %s\n", qPrintable(SettingsStore::configFilePath()));
        return 0;
    }

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    Verifier::init();

    // 设置先建：Theme / RegistryModel 的覆盖项都从它来。
    SettingsStore settings;

    // 预览用：换主题目录（比如临时目录里的亮色主题）而不改用户配置。
    Theme theme(qEnvironmentVariable("OMART_THEME_DIR"));
    theme.setThemeMode(settings.themeMode());
    theme.setRadiusOverride(settings.radiusOverride());
    theme.setTextSizeOverride(settings.textSizeOverride());

    Http http;
    CatalogModel catalog(&http);
    RegistryModel registry(&http);
    registry.setForcedBase(settings.effectiveRegistryBase());
    settings.attach(&catalog, &registry, &http);
    InstalledService installed;
    Installer installer;
    UpdateService updates(&installed, &installer, &settings, &http);

    QObject::connect(&settings, &SettingsStore::registryBaseChanged, &registry, [&settings, &registry]() {
        registry.setForcedBase(settings.effectiveRegistryBase());
    });
    QObject::connect(&settings, &SettingsStore::themeModeChanged, &theme, [&settings, &theme]() {
        theme.setThemeMode(settings.themeMode());
    });
    QObject::connect(&settings, &SettingsStore::radiusOverrideChanged, &theme, [&settings, &theme]() {
        theme.setRadiusOverride(settings.radiusOverride());
    });
    QObject::connect(&settings, &SettingsStore::textSizeOverrideChanged, &theme, [&settings, &theme]() {
        theme.setTextSizeOverride(settings.textSizeOverride());
    });

    // 隐藏 helper：打印设置的 JSON + 数据面板信息（验证持久化用）。
    if (parser.isSet(dumpSettingsOpt)) {
        // 缓存大小是后台线程数的：等它算完（最多 1.5 秒）再打印，和界面里看到的一致。
        QEventLoop sizesLoop;
        QObject::connect(&settings, &SettingsStore::dataInfoChanged, &sizesLoop, &QEventLoop::quit);
        QTimer::singleShot(1500, &sizesLoop, &QEventLoop::quit);
        settings.refreshDataInfo();   // 同步发一次 dataInfoChanged（loop 没跑时 quit() 无效果）
        sizesLoop.exec();
        QJsonObject values;
        values.insert(QStringLiteral("registryBase"), settings.registryBase());
        values.insert(QStringLiteral("themeMode"), settings.themeMode());
        values.insert(QStringLiteral("radiusOverride"), settings.radiusOverride());
        values.insert(QStringLiteral("textSizeOverride"), settings.textSizeOverride());
        values.insert(QStringLiteral("autoCheckUpdates"), settings.autoCheckUpdates());
        values.insert(QStringLiteral("appUpdateFeed"), settings.appUpdateFeed());
        QJsonObject root;
        root.insert(QStringLiteral("settings"), values);
        root.insert(QStringLiteral("data"), QJsonObject::fromVariantMap(settings.dataInfo()));
        // 应用后的实际生效值（Theme / RegistryModel）。
        QJsonObject applied;
        applied.insert(QStringLiteral("themeEffectiveMode"), theme.effectiveMode());
        applied.insert(QStringLiteral("themeLight"), theme.light());
        applied.insert(QStringLiteral("themeRadius"), theme.radius());
        applied.insert(QStringLiteral("themeTextSize"), theme.textSize());
        applied.insert(QStringLiteral("themeBackground"), theme.background().name());
        applied.insert(QStringLiteral("themeAccent"), theme.accent().name());
        applied.insert(QStringLiteral("registryForcedBase"), registry.forcedBase());
        applied.insert(QStringLiteral("registryBaseUrl"), registry.baseUrl());
        root.insert(QStringLiteral("applied"), applied);
        printf("%s\n", QJsonDocument(root).toJson(QJsonDocument::Indented).constData());
        return 0;
    }

    // 隐藏 helper：无界面跑一次更新检查并打印结果（验证插件/app 更新检测用）。
    if (parser.isSet(checkUpdatesOpt)) {
        QEventLoop loop;
        QObject::connect(&updates, &UpdateService::checkFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        updates.checkNow();
        if (updates.checking())
            loop.exec();
        QJsonObject root;
        root.insert(QStringLiteral("error"), updates.error());
        root.insert(QStringLiteral("lastChecked"), updates.lastChecked());
        root.insert(QStringLiteral("pluginUpdatesCount"), updates.pluginUpdatesCount());
        root.insert(QStringLiteral("pluginUpdates"), QJsonArray::fromVariantList(updates.pluginUpdates()));
        root.insert(QStringLiteral("currentAppVersion"), updates.currentAppVersion());
        root.insert(QStringLiteral("appUpdateAvailable"), updates.appUpdateAvailable());
        root.insert(QStringLiteral("latestAppVersion"), updates.latestAppVersion());
        root.insert(QStringLiteral("appUpdateUrl"), updates.appUpdateUrl());
        root.insert(QStringLiteral("appUpdateError"), updates.appUpdateError());
        root.insert(QStringLiteral("installKind"), updates.installKind());
        root.insert(QStringLiteral("installOwner"), updates.installOwner());
        root.insert(QStringLiteral("applyAction"), updates.applyAction());
        root.insert(QStringLiteral("asset"), updates.appUpdateAsset());
        printf("%s\n", QJsonDocument(root).toJson(QJsonDocument::Indented).constData());
        return 0;
    }

    // 隐藏 helper：只打印自身更新状态（安装方式、最新版本、动作标签）。
    if (parser.isSet(appUpdateInfoOpt)) {
        QEventLoop loop;
        QObject::connect(&updates, &UpdateService::checkFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        updates.checkNow();
        if (updates.checking())
            loop.exec();
        printf("%s\n", QJsonDocument(QJsonObject::fromVariantMap(updates.appUpdateInfo())).toJson(QJsonDocument::Indented).constData());
        return 0;
    }

    // 隐藏 helper：检查 + 执行自身更新（包 / git / 独立二进制），打印日志。
    if (parser.isSet(applyAppUpdateOpt)) {
        QEventLoop loop;
        bool finished = false;
        bool ok = false;
        QObject::connect(&updates, &UpdateService::checkFinished, &loop, [&]() {
            updates.applyAppUpdate();
        });
        QObject::connect(&updates, &UpdateService::applyFinished, &loop, [&](bool success, const QString &) {
            finished = true;
            ok = success;
            loop.quit();
        });
        QTimer::singleShot(300000, &loop, &QEventLoop::quit);
        updates.checkNow();
        if (updates.checking() && !finished)
            loop.exec();
        // 「打开release页」这种不走 applyFinished 的路径：如果 check 完没触发 apply，直接调一次。
        if (!finished && !updates.applying() && updates.installKind() != QLatin1String("unknown"))
            updates.applyAppUpdate();
        QJsonObject root;
        root.insert(QStringLiteral("installKind"), updates.installKind());
        root.insert(QStringLiteral("installOwner"), updates.installOwner());
        root.insert(QStringLiteral("appUpdateAvailable"), updates.appUpdateAvailable());
        root.insert(QStringLiteral("latestAppVersion"), updates.latestAppVersion());
        root.insert(QStringLiteral("applyAction"), updates.applyAction());
        root.insert(QStringLiteral("finished"), finished);
        root.insert(QStringLiteral("ok"), ok);
        root.insert(QStringLiteral("applyLog"), updates.applyLog());
        printf("%s\n", QJsonDocument(root).toJson(QJsonDocument::Indented).constData());
        return ok ? 0 : 1;
    }

    // 隐藏 helper：无界面“检查 + 全部更新”，打印结果（验证 updateAll → omarchy plugin update）。
    if (parser.isSet(updateAllOpt)) {
        QEventLoop loop;
        bool finished = false;
        QObject::connect(&updates, &UpdateService::checkFinished, &loop, [&]() { updates.updateAll(); });
        QObject::connect(&updates, &UpdateService::updatesFinished, &loop, [&](int, int) {
            finished = true;
            loop.quit();
        });
        QTimer::singleShot(120000, &loop, &QEventLoop::quit);
        updates.checkNow();
        if (updates.checking() && !finished)
            loop.exec();
        QJsonObject root;
        root.insert(QStringLiteral("updateTotal"), updates.updateTotal());
        root.insert(QStringLiteral("updateDone"), updates.updateDone());
        root.insert(QStringLiteral("updatesFinished"), finished);
        root.insert(QStringLiteral("pluginUpdatesCountAfter"), updates.pluginUpdatesCount());
        root.insert(QStringLiteral("pluginUpdates"), QJsonArray::fromVariantList(updates.pluginUpdates()));
        root.insert(QStringLiteral("installerLog"), installer.log());
        printf("%s\n", QJsonDocument(root).toJson(QJsonDocument::Indented).constData());
        return 0;
    }

    // 隐藏 helper：无界面点一次“Reset catalog index”（删 SQLite + 重新拉 JSON 建库）。
    if (parser.isSet(resetIndexOpt)) {
        QEventLoop loop;
        QObject::connect(&catalog, &CatalogModel::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(120000, &loop, &QEventLoop::quit);
        settings.resetCatalogIndex();
        if (catalog.loading())
            loop.exec();
        QJsonObject root;
        root.insert(QStringLiteral("count"), catalog.total());
        root.insert(QStringLiteral("loading"), catalog.loading());
        root.insert(QStringLiteral("error"), catalog.error());
        root.insert(QStringLiteral("etag"), catalog.dbEtag());
        root.insert(QStringLiteral("dbSize"), QFileInfo(catalog.dbPath()).size());
        printf("%s\n", QJsonDocument(root).toJson(QJsonDocument::Indented).constData());
        return 0;
    }

    QObject::connect(&installed, &InstalledService::changed, &app, [&]() {
        catalog.setInstalled(installed.ids());
        registry.setInstalled(installed.ids());
    });
    QObject::connect(&installer, &Installer::finished, &app, [&](const QString &, bool, const QString &) {
        installed.refresh();
    });

    catalog.setInstalled(installed.ids());
    registry.setInstalled(installed.ids());

    // 目录：有 SQLite 索引时重验证（If-None-Match）；没有索引时首次拉取并构建索引。
    catalog.reload();

    if (parser.isSet(verifyOpt))
        return runVerify(catalog);

    QQmlApplicationEngine engine;
    QVariantMap opts;
    opts.insert(QStringLiteral("source"), parser.value(sourceOpt));
    opts.insert(QStringLiteral("query"), parser.value(queryOpt));
    opts.insert(QStringLiteral("row"), parser.value(rowOpt).toInt());
    opts.insert(QStringLiteral("shot"), !parser.value(shotOpt).isEmpty());
    opts.insert(QStringLiteral("dialog"), parser.value(dialogOpt));
    engine.rootContext()->setContextProperty(QStringLiteral("appOptions"), opts);
    engine.rootContext()->setContextProperty(QStringLiteral("catalog"), &catalog);
    engine.rootContext()->setContextProperty(QStringLiteral("registry"), &registry);
    engine.rootContext()->setContextProperty(QStringLiteral("installed"), &installed);
    engine.rootContext()->setContextProperty(QStringLiteral("installer"), &installer);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("settings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("updates"), &updates);

    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [&app]() { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    const bool benchNoUi = parser.isSet(benchOpt) && qEnvironmentVariableIsSet("OPS_BENCH_NO_UI");
    if (parser.isSet(benchOpt))
        fprintf(stderr, "RSS before loading data: %.1f MB\n", processRssMb());

    if (!benchNoUi) {
        const qint64 engineStart = traceElapsedMs();
        engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
        if (parser.isSet(benchOpt))
            fprintf(stderr, "engine.load: %lld ms\n", (long long)(traceElapsedMs() - engineStart));
        if (engine.rootObjects().isEmpty())
            return 1;
    }
    if (parser.isSet(benchOpt))
        fprintf(stderr, "RSS after engine/data wiring: %.1f MB\n", processRssMb());

    if (parser.isSet(benchOpt)) {
        auto *bench = new QTimer(&app);
        bench->setInterval(20);
        // bench 是 if 块里的局部变量：lambda 里按引用捕获会在块结束后悬空（栈槽被复用），
        // 所以显式按值捕获这个指针。
        QObject::connect(bench, &QTimer::timeout, &app, [&, bench]() {
            if (catalog.total() == 0)
                return;
            bench->stop();
            const qint64 ready = startup.elapsed();
            fprintf(stderr, "startup -> catalog ready: %lld ms (model ready clock: %lld ms, process clock: %lld ms, RSS at ready: %.1f MB)\n",
                    (long long)ready, (long long)catalog.readyAtMs(), (long long)traceElapsedMs(), processRssMb());
            fprintf(stderr, "index: %s (etag %s)\n", qPrintable(catalog.dbPath()), qPrintable(catalog.dbEtag()));
            fprintf(stderr, "index open (serve+meta+facets): %d ms; rebuild (query+reset): %d ms; last query RTT: %d ms\n",
                    catalog.lastOpenMs(), catalog.lastRebuildMs(), catalog.lastQueryMs());
            fprintf(stderr, "index build (worker): %d ms wall, %d ms reported by omart-catalog (json parse + sqlite)\n",
                    catalog.lastParseMs(), catalog.lastBuildMs());

            const QStringList queries = {QStringLiteral("weather"), QStringLiteral("bar"), QStringLiteral("ai"),
                                         QStringLiteral("bluetooth"), QStringLiteral("system"), QStringLiteral("media"),
                                         QStringLiteral("power"), QStringLiteral("volume"), QStringLiteral("clipboard"),
                                         QStringLiteral("notes")};
            QElapsedTimer ft;
            qint64 total = 0;
            for (const QString &q : queries) {
                ft.restart();
                catalog.setSearch(q);
                total += ft.elapsed();
            }
            fprintf(stderr, "search+filter+sort avg: %.2f ms (%d queries)\n", double(total) / queries.size(), int(queries.size()));

            ft.restart();
            catalog.setSearch(QString());
            catalog.setSort(QStringLiteral("stars"));
            fprintf(stderr, "sort by stars: %lld ms\n", (long long)ft.elapsed());

            ft.restart();
            catalog.setCategory(QStringLiteral("Widgets"));
            fprintf(stderr, "category=Widgets: %lld ms\n", (long long)ft.elapsed());

            // 跨块按需取行（模型里没缓存的行才向助手发 query）。
            ft.restart();
            catalog.get(catalog.count() - 1);
            fprintf(stderr, "on-demand block fetch (get last row): %lld ms\n", (long long)ft.elapsed());
            fprintf(stderr, "helper: %d round trips, %lld ms total, %d restarts\n", catalog.helperRequests(),
                    (long long)catalog.helperRequestMs(), catalog.helperRestarts());

            struct rusage ru{};
            getrusage(RUSAGE_SELF, &ru);
#ifdef Q_OS_MACOS
            const double peak = double(ru.ru_maxrss) / (1024.0 * 1024.0);
#else
            const double peak = double(ru.ru_maxrss) / 1024.0;
#endif
            fprintf(stderr, "current RSS: %.1f MB, peak RSS: %.1f MB\n", processRssMb(), peak);
            QCoreApplication::quit();
        });
        bench->start();
    }

    const QString shotPath = parser.value(shotOpt);
    if (!shotPath.isEmpty()) {
        const int delay = parser.value(shotDelayOpt).toInt();
        auto *elapsed = new QElapsedTimer();
        elapsed->start();
        auto *timer = new QTimer(&app);
        timer->setInterval(250);
        QObject::connect(timer, &QTimer::timeout, &app, [&engine, &catalog, &registry, timer, elapsed, delay, shotPath]() {
            const bool ready = catalog.count() > 0 || registry.count() > 0;
            if (elapsed->elapsed() < delay || (!ready && elapsed->elapsed() < 25000))
                return;
            timer->stop();
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0))) {
                const QImage img = window->grabWindow();
                if (!img.isNull())
                    img.save(shotPath);
            }
            QCoreApplication::quit();
        });
        timer->start();
    }

    // 设置里开了自动检查：启动后稍等一下再查（插件 git fetch 在 worker 线程、
    // app 更新走异步 HTTP，不阻塞启动）。--bench 不查，免得影响启动计时。
    if (!parser.isSet(benchOpt)) {
        QTimer::singleShot(1500, &app, [&updates, &settings]() {
            if (settings.autoCheckUpdates() && !updates.checking())
                updates.checkNow();
        });
    }

    return app.exec();
}
