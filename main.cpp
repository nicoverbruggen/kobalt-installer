#include "window_p.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("Kobalt Installer");
    app.setStyle("Fusion");
    applyTheme(app);
    // Set the font after the style sheet. On macOS a new style sheet gives labels and buttons
    // the system font again.
    const bool fontsLoaded = registerFonts(app);
    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption smoke("smoke-test", "Initialize the installer and exit without writing to a Kobo.");
    const QCommandLineOption capture("capture", "Save the initial window during a smoke test.", "path");
    const QCommandLineOption drive("drive", "Add a fixture drive during a smoke test.", "folder");
    const QCommandLineOption openList("open-list", "Open the drive dropdown in a smoke test capture.");
    const QCommandLineOption releaseFixture("release-fixture", "Read release metadata for a smoke test.", "path");
    const QCommandLineOption installing("installing", "Capture the installation step during a smoke test.");
    const QCommandLineOption removing("removing", "Capture the removal confirmation during a smoke test.");
    parser.addOptions({smoke, capture, drive, openList, releaseFixture, installing, removing});
    parser.process(app);
    const bool testing = parser.isSet(smoke);
    if (testing && !fontsLoaded)
        return 1;
    QByteArray json;
    if (testing && parser.isSet(releaseFixture)) {
        QFile fixture(parser.value(releaseFixture));
        if (!fixture.open(QIODevice::ReadOnly))
            return 1;
        json = fixture.readAll();
    }
    Window window(testing, parser.values(drive), json);
    if (testing && parser.isSet(installing))
        window.showInstalling();
    if (testing && parser.isSet(removing))
        window.showRemoval();
    if (!testing || parser.isSet(capture))
        window.show();
    if (testing) {
        QTimer::singleShot(0, &app, [&] {
            const bool captured = !parser.isSet(capture)
                    || window.capture(parser.value(capture), parser.isSet(openList));
            app.exit(captured ? 0 : 1);
        });
    }
    return app.exec();
}
