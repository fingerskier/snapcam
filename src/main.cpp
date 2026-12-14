// snapcam — look through a webcam, take a snapshot or record a video.

#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QDir>
#include <QLocalSocket>
#include <QLockFile>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QUrl>

#include "backend.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("snapcam");
    app.setApplicationVersion("0.1.0");

    // Matches the window to snapcam.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("snapcam");
    app.setWindowIcon(QIcon::fromTheme("snapcam"));

    // A camera can only be read by one program, so a second Snapcam would only
    // show an error. Bring the window already open to the front instead.
    const QString instance = "snapcam-" + qEnvironmentVariable("USER", "user");
    // The lock decides who is first, so two launched at the same moment can't
    // both think they are; it frees itself if its owner crashed.
    QLockFile lock(QDir(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)).filePath(instance + ".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        QLocalSocket running;
        running.connectToServer(instance);
        if (running.waitForConnected(300)) {
            running.write("show");
            running.waitForBytesWritten(300);
            return 0;
        }
        // Locked but not answering: the other one is on its way out, finishing
        // a recording. Wait for it rather than quit and show nothing.
        lock.tryLock(65000);
    }
    // Only the lock's owner gets here, so any socket left behind is stale.
    QLocalServer::removeServer(instance);
    QLocalServer server;
    server.listen(instance);
    // Stop answering once we are quitting, so a new launch doesn't hand
    // itself over to a window that is about to go.
    QObject::connect(&app, &QGuiApplication::aboutToQuit, &server, &QLocalServer::close);

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
        while (auto *caller = server.nextPendingConnection())
            caller->deleteLater();
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
            window->show();
            window->raise();
            window->requestActivate();
        }
        // Wayland doesn't let a window take focus by itself; on Hyprland the
        // compositor will do it when asked.
        if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
            QProcess::startDetached("hyprctl", {"dispatch", "focuswindow", "class:snapcam"});
    });

    return app.exec();
}
