#include "quarry/cli/cli.h"
#include "ui/language_manager.h"
#include "ui/single_instance.h"
#include "ui/update_checker.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QList>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QtSystemDetection>

#include <cstdio>

namespace {

// `quarry --check-https`: the packaging tests run it to prove that the package can reach the update
// server (a package without Qt's TLS plugin cannot). It makes the update checker's own request; any
// HTTP answer passes (404: nothing published yet; 403 or 429: GitHub's rate limit).
int checkHttps()
{
    quarry::ui::UpdateChecker checker;
    QObject::connect(&checker, &quarry::ui::UpdateChecker::stateChanged, &checker, [&checker] {
        if (checker.state() != quarry::ui::UpdateChecker::Checking)
            QCoreApplication::quit();
    });
    for (int attempt = 1; attempt <= 3; ++attempt) {
        checker.check(false);
        QCoreApplication::exec();
        if (checker.httpStatus() != 0) {
            std::printf("HTTPS ok: the update server answered %d\n", checker.httpStatus());
            return 0;
        }
        std::fprintf(stderr, "HTTPS attempt %d failed: %s\n", attempt,
                     qPrintable(checker.networkError()));
        if (attempt < 3)
            QThread::sleep(5);
    }
    return 1;
}

} // namespace

int main(int argc, char *argv[])
{
    QElapsedTimer sinceStart; // for --bench-startup; started before anything else
    sinceStart.start();
#ifdef Q_OS_LINUX
    // Open/save dialogs come from the desktop (xdg-desktop-portal: GTK, KDE...) instead of Qt's own
    // QML fallback. The user's QT_QPA_PLATFORMTHEME wins; Qt falls back to its own dialog only when
    // no portal is running.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME"))
        qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
#endif
    {
        // `quarry --docs` and `quarry mod ...` need no window: answer before the GUI starts.
        // (Windows: this binary has no console; quarry.com, built from the same code, prints.)
        QStringList args;
        for (int i = 0; i < argc; ++i)
            args.append(QString::fromLocal8Bit(argv[i]));
        if (args.contains(QStringLiteral("--check-https"))) {
            QCoreApplication netApp(argc, argv);
            return checkHttps();
        }
        if (quarry::cli::isCliInvocation(args)) {
            QCoreApplication cliApp(argc, argv);
            QTextStream out(stdout);
            QTextStream err(stderr);
            const int code = quarry::cli::run(cliApp.arguments(), out, err);
            out.flush();
            err.flush();
            return code;
        }
    }
    QGuiApplication app(argc, argv);
    // --bench-startup also prints where the time goes, to stderr.
    const bool bench = app.arguments().contains(QStringLiteral("--bench-startup"));
    const auto mark = [&](const char *what) {
        if (bench)
            std::fprintf(stderr, "TRACE %6lld ms %s\n",
                         static_cast<long long>(sinceStart.elapsed()), what);
    };
    mark("QGuiApplication");
    QCoreApplication::setOrganizationName(QStringLiteral("Quarry"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("quarry.dev"));
    // Window and taskbar icon where the exe/bundle has none (Linux); same resource as the About
    // dialog.
    QGuiApplication::setWindowIcon(
        QIcon(QStringLiteral(":/qt/qml/Quarry/assets/app/quarry-256.png")));
    QCoreApplication::setApplicationName(QStringLiteral("Quarry"));
    QCoreApplication::setApplicationVersion(QStringLiteral(QUARRY_VERSION));

    // Keyboard-only use is a requirement: every control takes Tab focus on every platform.
    QGuiApplication::styleHints()->setTabFocusBehavior(Qt::TabFocusAllControls);

    const bool smoke = app.arguments().contains(QStringLiteral("--smoke"));

    // The provider scan and the connection store start after the first frame
    // (ConnectionController::start), so they are not part of the startup path.

    // `quarry file.sql...` (and "Open with"): the running Quarry takes the files if there is one.
    QList<QUrl> files;
    quarry::ui::SingleInstance instance;
    if (!smoke && !bench) {
        QStringList paths;
        for (const QString &arg : app.arguments().mid(1))
            if (!arg.startsWith(QLatin1Char('-')))
                paths.append(QFileInfo(arg).absoluteFilePath());
        const QString name = quarry::ui::SingleInstance::defaultName();
        if (quarry::ui::SingleInstance::send(name, paths)) {
            if (!paths.isEmpty())
                return 0;
        } else {
            instance.listen(name);
        }
        for (const QString &path : std::as_const(paths))
            files.append(QUrl::fromLocalFile(path));
    }

    // Before the engine: the first frame is already translated. The engine reuses this instance.
    quarry::ui::LanguageManager language(nullptr);
    mark("language");

    QQmlApplicationEngine engine;
    mark("engine");
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    // Any QML warning means the toolchain or deployment is broken. A flag, not exit():
    // warnings raised while loading arrive before exec(), where exit() is a no-op.
    bool qmlWarnings = false;
    if (smoke) {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &app, [&qmlWarnings](const QList<QQmlError> &errors) {
                for (const QQmlError &e : errors)
                    std::fprintf(stderr, "QML warning: %s\n", qPrintable(e.toString()));
                qmlWarnings = true;
            });
    }

    engine.loadFromModule("Quarry", "Main");
    mark("loadFromModule");
    if (engine.rootObjects().isEmpty())
        return 1;

    QObject *root = engine.rootObjects().constFirst();
    const auto openFiles = [root](const QList<QUrl> &urls) {
        QMetaObject::invokeMethod(root, "openSqlFiles", Q_ARG(QVariant, QVariant::fromValue(urls)));
    };
    QObject::connect(&instance, &quarry::ui::SingleInstance::received, root,
                     [openFiles](const QStringList &paths) {
                         QList<QUrl> urls;
                         for (const QString &path : paths)
                             urls.append(QUrl::fromLocalFile(path));
                         openFiles(urls);
                     });
    if (!files.isEmpty())
        openFiles(files);

    if (bench) {
        // Metric for docs/PERFORMANCE.md §2: process start (main) to the first presented frame.
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        if (window == nullptr)
            return 1;
        QObject::connect(
            window, &QQuickWindow::frameSwapped, &app,
            [&sinceStart, &app, &mark] {
                mark("first frame");
                std::printf("{\"metric\":\"startup_first_frame_ms\",\"value\":%lld}\n",
                            static_cast<long long>(sinceStart.elapsed()));
                std::fflush(stdout);
                app.quit();
            },
            Qt::SingleShotConnection);
        QTimer::singleShot(10000, &app, &QCoreApplication::quit); // never hang a CI job
    }

    if (smoke) {
        // The About dialog's license text is a resource linked from its own object library: make
        // sure a link change did not drop it.
        if (!QFile::exists(QStringLiteral(":/licenses/THIRD_PARTY_LICENSES.txt"))) {
            std::fprintf(stderr, "Missing resource :/licenses/THIRD_PARTY_LICENSES.txt\n");
            return 3;
        }
        QTimer::singleShot(500, &app, &QCoreApplication::quit);
    }

    const int code = app.exec();
    return qmlWarnings ? 2 : code;
}
