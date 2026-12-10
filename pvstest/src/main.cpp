// pvstest — Hardware test utility for the PVS Portable Voice Synthesizer.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "backend.h"
#include "oledview.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("pvstest");
    app.setApplicationVersion("0.1.0");

    // Matches the window to pvstest.desktop so Hyprland and the Omarchy
    // launcher pick up the installed icon and app id.
    app.setDesktopFileName("pvstest");
    app.setWindowIcon(QIcon::fromTheme("pvstest"));

    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);

    qmlRegisterType<OledView>("PvsTest", 1, 0, "OledView");

    Theme theme;
    PortalFilePicker filePicker;
    Backend backend(true, &filePicker);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::retranslate);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    return app.exec();
}
