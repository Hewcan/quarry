#include "ui/language_manager.h"

#include "quarry/cli/cli.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTextStream>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTimer>
#include <QtSystemDetection>

#include <cstdio>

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
