#include "window_p.h"

#include <QDeadlineTimer>
#include <QTemporaryDir>

namespace {
void check(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void writeFixture(const QString &path, const QByteArray &data)
{
    QFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "Could not write fixture");
}

template<class Widget>
Widget *visibleControl(Window &window, const QString &text)
{
    for (auto *widget : window.findChildren<Widget *>()) {
        if (widget->isVisible() && widget->text() == text)
            return widget;
    }
    throw std::runtime_error(("Missing control: " + text).toStdString());
}

void driveSwap()
{
    QTemporaryDir drive;
    check(drive.isValid(), "Could not create fixture drive");
    QDir root(drive.path());
    check(root.mkpath(".kobo") && root.mkpath(".adds/kobalt"), "Could not create fixture folders");
    const auto version = root.filePath(".kobo/version");
    writeFixture(version, "first,,4.38.21908,,,model");
    writeFixture(root.filePath(".adds/kobalt/uninstall"), "installed");
    const QByteArray releases = R"([{"tag_name":"v1.0","published_at":"2026-11-01T00:00:00Z",
        "assets":[{"name":"Kobalt-qt5.zip","state":"uploaded","size":1,
        "digest":"sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
        "browser_download_url":"https://github.com/nicoverbruggen/kobalt/releases/download/v1.0/Kobalt-qt5.zip"}]}])";
    const QStringList roots{drive.path()};
    Window window(true, roots, releases);
    window.show();
    visibleControl<QPushButton>(window, "Remove…")->click();
    visibleControl<QPushButton>(window, "Remove Kobalt")->click();
    QDeadlineTimer deadline(5000);
    QPushButton *done = nullptr;
    for (auto *button : window.findChildren<QPushButton *>())
        if (button->text() == "Done")
            done = button;
    check(done && done->text() == "Done", "Missing Done button");
    while (!done->isVisible() && !deadline.hasExpired()) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    check(done->isVisible(), "Removal did not reach the eject step");
    done->click();

    const auto rescan = [&] { window.showDevices(installer::detectDevices(roots), {}); };
    rescan();
    auto *status = visibleControl<QLabel>(window, "Removal queued. Safely eject the Kobo to remove Kobalt.");
    auto *install = visibleControl<QPushButton>(window, "Install Kobalt");
    check(!install->isEnabled(), "Install was enabled for the Kobo awaiting eject");
    writeFixture(version, "second,,4.38.21908,,,model");
    rescan();
    check(status->isVisible() && status->text().isEmpty(), "Replacement inherited the eject notice");
    check(install->isVisible() && install->isEnabled(), "Replacement could not install Kobalt");

    writeFixture(version, "first,,4.38.21908,,,model");
    rescan();
    check(status->text().isEmpty() && install->isEnabled(), "Reconnecting restored a stale eject notice");
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    try {
        driveSwap();
        return 0;
    } catch (const std::exception &error) {
        qCritical("%s", error.what());
        return 1;
    }
}
