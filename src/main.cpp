// snapcam — look through a webcam, take a snapshot or record a video.

#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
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
    {
        QLocalSocket running;
        running.connectToServer(instance);
        if (running.waitForConnected(300)) {
            running.write("show");
            running.waitForBytesWritten(300);
            return 0;
        }
    }
    // Nobody answered, so a socket left by a crash is stale and safe to drop.
    QLocalServer::removeServer(instance);
    QLocalServer server;
    server.listen(instance);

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
