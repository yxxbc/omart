#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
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
#include "theme.h"
#include "verifier.h"

int main(int argc, char *argv[])
{
    QElapsedTimer startup;
    startup.start();

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omarchy-plugin-store"));
    app.setApplicationDisplayName(QStringLiteral("Omarchy 插件商店"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    app.setOrganizationName(QStringLiteral("mac"));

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

    QQuickStyle::setStyle(QStringLiteral("Basic"));
    Verifier::init();

    Http http;
    CatalogModel catalog(&http);
    RegistryModel registry(&http);
    InstalledService installed;
    Installer installer;
    Theme theme;

    QObject::connect(&installed, &InstalledService::changed, &app, [&]() {
        catalog.setInstalled(installed.ids());
        registry.setInstalled(installed.ids());
    });
    QObject::connect(&installer, &Installer::finished, &app, [&](const QString &, bool, const QString &) {
        installed.refresh();
    });

    catalog.setInstalled(installed.ids());
    registry.setInstalled(installed.ids());

    QQmlApplicationEngine engine;
    QVariantMap opts;
    opts.insert(QStringLiteral("source"), parser.value(sourceOpt));
    opts.insert(QStringLiteral("query"), parser.value(queryOpt));
    opts.insert(QStringLiteral("row"), parser.value(rowOpt).toInt());
    opts.insert(QStringLiteral("shot"), !parser.value(shotOpt).isEmpty());
    engine.rootContext()->setContextProperty(QStringLiteral("appOptions"), opts);
    engine.rootContext()->setContextProperty(QStringLiteral("catalog"), &catalog);
    engine.rootContext()->setContextProperty(QStringLiteral("registry"), &registry);
    engine.rootContext()->setContextProperty(QStringLiteral("installed"), &installed);
    engine.rootContext()->setContextProperty(QStringLiteral("installer"), &installer);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);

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
    } else {
        catalog.reload();
    }
    if (parser.isSet(benchOpt))
        fprintf(stderr, "RSS after engine/data wiring: %.1f MB\n", processRssMb());

    if (parser.isSet(benchOpt)) {
        auto *bench = new QTimer(&app);
        bench->setInterval(100);
        QObject::connect(bench, &QTimer::timeout, &app, [&]() {
            if (catalog.total() == 0)
                return;
            bench->stop();
            const qint64 ready = startup.elapsed();
            fprintf(stderr, "startup -> catalog ready: %lld ms (process clock: %lld ms, RSS at ready: %.1f MB)\n", (long long)ready, (long long)traceElapsedMs(), processRssMb());
            fprintf(stderr, "catalog parse (worker): %d ms; first rebuild: %d ms\n",
                    catalog.lastParseMs(), catalog.lastRebuildMs());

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

    return app.exec();
}
