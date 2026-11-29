#include "installer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <miniz.h>

#include <algorithm>
#include <stdexcept>

namespace {
constexpr auto asset = ".adds/kobalt/assets/fonts/fixture.ttf";
constexpr auto manifest = ".adds/kobalt/assets/manifest.json";
constexpr auto qt5 = ".kobo/KoboRoot.tgz";
constexpr auto qt6 = ".kobo/Kobo.tgz";

void check(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void put(const QString &root, const QString &path, const QByteArray &bytes)
{
    QFile file(QDir(root).filePath(path));
    check(QDir().mkpath(QFileInfo(file).absolutePath()), "Could not create fixture directory");
    check(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
          "Could not write fixture");
}

QByteArray read(const QString &path)
{
    QFile file(path);
    check(file.open(QIODevice::ReadOnly), "Could not open fixture");
    return file.readAll();
}

QByteArray digest(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

QByteArray package(const char *update, const char *assetPath = asset)
{
    const QByteArray data("fixture");
    const auto list = QJsonArray{QJsonObject{{"path", "fonts/fixture.ttf"},
                                           {"size", data.size()}, {"sha256", QString(digest(data))}}};
    const auto json = QJsonDocument(QJsonObject{{"schema", 1}, {"version", "v1.0-beta.10"},
                                               {"files", list}}).toJson();
    const auto archive = QByteArray::fromHex("1f8b08");
    mz_zip_archive zip{};
    check(mz_zip_writer_init_heap(&zip, 0, 0), "Could not create fixture ZIP");
    void *bytes = nullptr;
    size_t size = 0;
    const bool saved = mz_zip_writer_add_mem(&zip, assetPath, data.constData(), data.size(), 0)
            && mz_zip_writer_add_mem(&zip, manifest, json.constData(), json.size(), 0)
            && mz_zip_writer_add_mem(&zip, update, archive.constData(), archive.size(), 0)
            && mz_zip_writer_finalize_heap_archive(&zip, &bytes, &size);
    mz_zip_writer_end(&zip);
    check(saved, "Could not save fixture ZIP");
    const QByteArray result(static_cast<const char *>(bytes), qsizetype(size));
    mz_free(bytes);
    return result;
}

// A beta 11 style package. `breakage` damages one part: checksum, extra, target or tag.
QByteArray releasePackage(const char *update, const QString &breakage = {})
{
    const QString current = ".adds/kobalt/releases/current/";
    const QList<QPair<QString, QByteArray>> payload{ { "libraries/kobalt.so", "reader" },
                                                     { "assets/manifest.json", "{}" },
                                                     { "assets/fonts/fixture.ttf", "fixture" } };
    QJsonObject files;
    for (const auto &[name, data] : payload)
        files[name] = QJsonObject{ { "size", data.size() },
                                   { "sha256", QString(digest(breakage == "checksum"
                                                                      && name == "libraries/kobalt.so"
                                                              ? QByteArray("other")
                                                              : data)) } };
    const auto json = QJsonDocument(QJsonObject{
            { "format", 1 },
            { "product", "kobalt-kobo" },
            { "target", breakage == "target" ? "qt6" : "qt5" },
            { "tag", breakage == "tag" ? "v1.0-beta.12" : "v1.0-beta.11" },
            { "files", files } }).toJson();
    const QByteArray version("v1.0-beta.11\n");
    const auto archive = QByteArray::fromHex("1f8b08");
    mz_zip_archive zip{};
    check(mz_zip_writer_init_heap(&zip, 0, 0), "Could not create release fixture ZIP");
    bool saved = true;
    const auto add = [&](const QString &path, const QByteArray &data) {
        saved = saved
                && mz_zip_writer_add_mem(&zip, path.toUtf8().constData(), data.constData(),
                                         data.size(), 0);
    };
    for (const auto &[name, data] : payload)
        add(current + "package/" + name, data);
    if (breakage == "extra")
        add(current + "package/libraries/extra.so", "unlisted");
    add(current + "version", version);
    add(current + "manifest.json", json);
    add(update, archive);
    void *bytes = nullptr;
    size_t size = 0;
    saved = saved && mz_zip_writer_finalize_heap_archive(&zip, &bytes, &size);
    mz_zip_writer_end(&zip);
    check(saved, "Could not save release fixture ZIP");
    const QByteArray result(static_cast<const char *>(bytes), qsizetype(size));
    mz_free(bytes);
    return result;
}

void installRelease(const installer::Device &device, const QByteArray &zip)
{
    installer::install(device, { "v1.0-beta.11", {}, digest(zip), zip.size() }, zip,
                       [](const auto &, int) {});
}

void install(const installer::Device &device, const QByteArray &zip,
             const installer::Progress &progress = [](const auto &, int) {})
{
    installer::install(device, {"v1.0-beta.10", {}, digest(zip), zip.size()}, zip, progress);
}

// The tag a local package names: releases/current/version, or the asset manifest's version.
QString packageTag(const QByteArray &zip)
{
    mz_zip_archive archive{};
    check(mz_zip_reader_init_mem(&archive, zip.constData(), zip.size(), 0), "Could not open the package");
    QString tag;
    size_t size = 0;
    if (void *bytes = mz_zip_reader_extract_file_to_heap(
                &archive, ".adds/kobalt/releases/current/version", &size, 0)) {
        tag = QString::fromUtf8(static_cast<const char *>(bytes), qsizetype(size)).trimmed();
        mz_free(bytes);
    } else if (void *bytes = mz_zip_reader_extract_file_to_heap(&archive, manifest, &size, 0)) {
        tag = QJsonDocument::fromJson(QByteArray(static_cast<const char *>(bytes), qsizetype(size)))
                      .object()
                      .value("version")
                      .toString();
        mz_free(bytes);
    }
    mz_zip_reader_end(&archive);
    check(!tag.isEmpty(), "The package names no version");
    return tag;
}

void rejects(const std::function<void()> &attempt, const char *message)
{
    try {
        attempt();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error(message);
}

void fixtureTests()
{
    QTemporaryDir fixture;
    check(fixture.isValid(), "Could not create the fake Kobo");
    const auto root = fixture.path();
    put(root, ".kobo/version", "fake-serial,,4.38.21908,,,fixture-model\n");
    put(root, ".adds/kobalt/reader-settings.json", "existing settings");
    const auto device = installer::readDevice(root);
    check(device.kobalt == installer::KobaltState::Missing, "Detected an install on a clean device");
    check(device.qtMajor == 5, "Expected firmware 4 to select Qt 5");
    rejects([&] { install(device, package(qt6)); }, "Accepted the wrong firmware ZIP");
    rejects([&] { install(device, package(qt5, "../escape")); }, "Accepted an invalid path");
    auto zip = package(qt5);
    rejects([&] {
        installer::install(device, {"v1.0-beta.10", {}, QByteArray(64, '0'), zip.size()}, zip,
                           [](const auto &, int) {});
    }, "Accepted a bad digest");
    check(!QFileInfo::exists(root + '/' + asset), "An invalid package wrote assets");
    put(root, qt6, "pending firmware");
    rejects([&] { install(device, zip); }, "Overwrote a pending firmware update");
    check(!QFileInfo::exists(root + '/' + asset), "Pending firmware did not block writes");
    check(QFile::remove(root + '/' + qt6), "Could not clear test firmware update");
    put(root, ".kobo/version", "other-serial,,4.38.21908,,,fixture-model\n");
    rejects([&] { install(device, zip); }, "Installed to a different device");
    const auto reconnected = installer::readDevice(root);
    check(!device.sameDrive(reconnected), "A replacement Kobo inherited the previous identity");
    put(root, ".adds/kobalt/.initialized", "1");
    check(installer::readDevice(root).kobalt == installer::KobaltState::RemovalPending,
          "Did not detect the pending removal");
    rejects([&] { install(reconnected, zip); }, "Ignored a pending removal");
    put(root, ".adds/kobalt/uninstall", "Existing install");
    check(installer::readDevice(root).kobalt == installer::KobaltState::Installed,
          "Did not detect installed Kobalt");
    check(QDir().mkpath(root + '/' + manifest), "Could not block the manifest write");
    rejects([&] { install(reconnected, zip); }, "Accepted a failed manifest write");
    check(!QFileInfo::exists(root + '/' + qt5), "Queued an update before all assets were ready");
    check(QDir().rmdir(root + '/' + manifest), "Could not clear the blocked manifest path");
    QList<int> percents;
    install(reconnected, zip, [&](const auto &, int percent) { percents.append(percent); });
    check(!percents.isEmpty() && percents.last() == 100
          && std::is_sorted(percents.cbegin(), percents.cend()),
          "Progress did not rise to 100 percent");
    check(read(root + '/' + asset) == "fixture", "Did not write the asset");
    check(read(root + '/' + qt5).startsWith(QByteArray::fromHex("1f8b")), "Did not queue the update");
    check(read(root + "/.adds/kobalt/reader-settings.json") == "existing settings",
          "Changed existing user data");

    put(root, ".kobo/version", "fake-serial,,5.18.12345,,,fixture-model\n");
    const auto qt6Device = installer::readDevice(root);
    check(qt6Device.qtMajor == 6, "Expected firmware 5 to select Qt 6");
    check(QFile::remove(root + '/' + qt5), "Could not clear the installed fixture update");
    install(qt6Device, package(qt6));
    check(QFileInfo::exists(root + '/' + qt6), "Did not queue the Qt 6 update");
    put(root, ".kobo/version", "fake-serial,,4.38.20000,,,fixture-model\n");
    rejects([&] { installer::readDevice(root); }, "Accepted firmware below minimum");
}

void versionAndRemovalTest()
{
    using installer::KobaltState;
    using installer::ReleaseChange;
    QTemporaryDir fixture;
    check(fixture.isValid(), "Could not create the removal fixture");
    const auto root = fixture.path();
    put(root, ".kobo/version", "first,,6.0.2,,,fixture-model\n");
    put(root, ".adds/kobalt/.initialized", "1");
    put(root, ".adds/kobalt/uninstall", "installed");
    put(root, manifest, R"({"version":"v1.0-beta.9"})");
    auto device = installer::readDevice(root);
    check(device.installedVersion == "v1.0-beta.9" && !device.versionFromBoot,
          "Did not fall back to the package manifest");
    put(root, ".adds/kobalt/last-boot.json", R"({"kobalt_version":"v1.0-beta.8"})");
    device = installer::readDevice(root);
    check(device.installedVersion == "v1.0-beta.8" && device.versionFromBoot,
          "The asset manifest overrode the last successful boot");

    check(installer::releaseChange("v1.0-beta.9", "v1.0-beta.10") == ReleaseChange::Upgrade,
          "Beta versions were compared as strings");
    check(installer::releaseChange("v1.0", "1.0.0") == ReleaseChange::Reinstall,
          "Equivalent release tags did not match");
    check(installer::releaseChange("v1.0", "v1.0-rc.2") == ReleaseChange::Downgrade,
          "A release candidate was considered newer than stable");
    check(installer::releaseChange("", "v1.0") == ReleaseChange::Unknown,
          "A missing installed version was treated as a release");

    put(root, ".adds/kobalt/last-boot.json", R"({"kobalt_version":"v1.0"})");
    rejects([&] { install(device, package(qt6)); }, "Queued a downgrade");
    check(!QFileInfo::exists(root + '/' + qt6), "A downgrade wrote an update archive");
    put(root, ".adds/kobalt/reader-settings.json", "existing settings");
    put(root, "Books/example.epub", "existing book");
    put(root, ".adds/kobalt/annotations/example/highlights.json", "existing highlights");
    put(root, qt6, "pending firmware");
    check(installer::readDevice(root).pendingUpdate, "Did not detect a staged firmware update");
    rejects([&] { installer::queueRemoval(device); }, "Removed Kobalt during a pending update");
    check(read(root + '/' + qt6) == "pending firmware", "Changed a pending firmware archive");
    check(QFile::remove(root + '/' + qt6), "Could not clear the fixture update");

    put(root, ".kobo/version", "second,,6.0.2,,,fixture-model\n");
    rejects([&] { installer::queueRemoval(device); }, "Removed Kobalt from a different device");
    installer::queueRemoval(installer::readDevice(root));
    check(installer::readDevice(root).kobalt == KobaltState::RemovalPending,
          "Removal did not clear the uninstall marker");
    check(read(root + "/.adds/kobalt/reader-settings.json") == "existing settings",
          "Removal changed the user settings");
    check(read(root + "/Books/example.epub") == "existing book", "Removal changed a book");
    check(read(root + "/.adds/kobalt/annotations/example/highlights.json") == "existing highlights",
          "Removal changed annotations");
    check(QFileInfo::exists(root + '/' + manifest), "Removal deleted managed assets");
}

// Beta 10 to beta 11: the release layout, the state after beta 11 has run, and removal.
void releaseLayoutTest()
{
    using installer::KobaltState;
    QTemporaryDir fixture;
    check(fixture.isValid(), "Could not create the release fixture");
    const auto root = fixture.path();
    const auto beta10 = [&] {
        put(root, ".kobo/version", "serial,,4.46.23852,,,fixture-model\n");
        put(root, ".adds/kobalt/.initialized", "1");
        put(root, ".adds/kobalt/uninstall", "installed");
        put(root, ".adds/kobalt/kobalt.sqlite", "reading data");
        put(root, ".adds/kobalt/reader-settings.json", "settings");
        put(root, ".adds/kobalt/last-boot.json", R"({"kobalt_version":"v1.0-beta.10"})");
        put(root, manifest, R"({"version":"v1.0-beta.10"})");
    };
    beta10();
    const auto device = installer::readDevice(root);
    check(device.kobalt == KobaltState::Installed && device.installedVersion == "v1.0-beta.10",
          "Did not read the beta 10 install");

    for (const auto &breakage : { "checksum", "extra", "target", "tag" })
        rejects([&] { installRelease(device, releasePackage(qt5, breakage)); },
                "Accepted a damaged release package");
    put(root, ".adds/kobalt/kobalt.sqlite-wal", "open database");
    rejects([&] { installRelease(device, releasePackage(qt5)); },
            "Copied a release over an open database");
    check(QFile::remove(root + "/.adds/kobalt/kobalt.sqlite-wal"), "Could not clear the journal");
    put(root, ".adds/kobalt/releases/.trial/attempt", "token");
    rejects([&] { installRelease(device, releasePackage(qt5)); }, "Ignored a pending update trial");
    check(QDir(root + "/.adds/kobalt/releases").removeRecursively(), "Could not clear the trial");
    check(!QFileInfo::exists(root + '/' + qt5), "A refused release queued an update");

    const QString blockedManifest = root + "/.adds/kobalt/releases/current/manifest.json";
    check(QDir().mkpath(blockedManifest), "Could not block the release manifest");
    rejects([&] { installRelease(device, releasePackage(qt5)); }, "Ignored a failed release manifest write");
    check(!QFileInfo::exists(root + '/' + qt5), "Queued firmware before the release manifest");
    check(QDir().rmdir(blockedManifest), "Could not unblock the release manifest");
    installRelease(device, releasePackage(qt5));
    const QString current = root + "/.adds/kobalt/releases/current/";
    check(read(current + "package/libraries/kobalt.so") == "reader", "Did not copy the reader");
    check(read(current + "version") == "v1.0-beta.11\n", "Did not copy the version");
    check(QFileInfo::exists(current + "manifest.json") && QFileInfo::exists(root + '/' + qt5),
          "Did not finish the release install");
    check(read(root + "/.adds/kobalt/kobalt.sqlite") == "reading data"
                  && read(root + "/.adds/kobalt/reader-settings.json") == "settings",
          "Changed the profile that Kobalt migrates");

    // What the device holds after beta 11 has started once.
    check(QFile::remove(root + '/' + qt5) && QFile::remove(root + "/.adds/kobalt/uninstall"),
          "Could not simulate the first start");
    put(root, ".adds/kobalt/releases/uninstall", "installed");
    put(root, ".adds/kobalt/userdata/last-boot.json", R"({"kobalt_version":"v1.0-beta.11"})");
    auto migrated = installer::readDevice(root);
    check(migrated.kobalt == KobaltState::Installed, "Did not see the release marker");
    check(migrated.installedVersion == "v1.0-beta.11" && migrated.versionFromBoot,
          "Read the version from the old profile");
    put(root, ".adds/kobalt/last-boot.json", R"({"kobalt_version":"v1.0-beta.12"})");
    check(installer::readDevice(root).installedVersion == "v1.0-beta.11",
          "The old profile overrode userdata/");
    check(QFile::remove(root + "/.adds/kobalt/userdata/last-boot.json"), "Could not clear the boot");
    put(root, ".adds/kobalt/last-boot.json", R"({"kobalt_version":"v1.0-beta.10"})");
    check(QFile::remove(root + "/.adds/kobalt/last-boot.json"), "Could not clear the old boot");
    check(installer::readDevice(root).installedVersion == "v1.0-beta.11",
          "Did not fall back to the release manifest");
    put(root, ".adds/kobalt/userdata/last-boot.json", R"({"kobalt_version":"v1.0-beta.9"})");
    rejects([&] { install(installer::readDevice(root), package(qt5)); },
            "Installed an old-layout build over the migrated profile");
    check(QFile::remove(root + "/.adds/kobalt/userdata/last-boot.json"), "Could not clear the boot");

    installer::queueRemoval(installer::readDevice(root));
    check(!QFileInfo::exists(root + "/.adds/kobalt/releases/uninstall"),
          "Removal kept the release marker");
    check(installer::readDevice(root).kobalt == KobaltState::RemovalPending,
          "Removal did not take effect");
}

void discoveryTest()
{
    QTemporaryDir first;
    QTemporaryDir second;
    QTemporaryDir unrelated;
    check(first.isValid() && second.isValid() && unrelated.isValid(),
          "Could not create the discovery fixtures");
    put(first.path(), ".kobo/version", "first,,4.38.21908,,,fixture-model\n");
    put(second.path(), ".kobo/version", "second,,6.0.2,,,fixture-model\n");
    const auto devices = installer::detectDevices({first.path(), unrelated.path(),
                                                 second.path(), first.path() + "/."});
    check(devices.size() == 2, "Expected two distinct Kobo drives");
    check(devices.at(0).qtMajor == 5 && devices.at(1).qtMajor == 6,
          "Device selection did not preserve each drive's firmware");

    QTemporaryDir old;
    QTemporaryDir future;
    check(old.isValid() && future.isValid(), "Could not create the unsupported fixtures");
    put(old.path(), ".kobo/version", "old,,4.20.14622,,,fixture-model\n");
    put(future.path(), ".kobo/version", "future,,7.1.0,,,fixture-model\n");
    QList<installer::Unsupported> unsupported;
    const auto supported = installer::detectDevices({old.path(), first.path(), unrelated.path(),
                                                   future.path(), old.path() + "/."}, &unsupported);
    check(supported.size() == 1, "An unsupported Kobo was listed for installation");
    check(unsupported.size() == 2, "Expected two distinct unsupported Kobo drives");
    check(unsupported.at(0).firmware == "4.20.14622" && unsupported.at(0).minimum == "4.38.21908",
          "Did not report the minimum firmware for an old Kobo");
    check(unsupported.at(1).firmware == "7.1.0" && unsupported.at(1).minimum.isEmpty(),
          "Reported a minimum firmware for an unknown firmware line");
}

void releaseTest()
{
    const auto entry = [](const QString &tag, const QString &date, bool draft) {
        const QJsonObject asset{
            {"name", "Kobalt-qt5.zip"}, {"state", "uploaded"}, {"size", 40},
            {"digest", QString("sha256:") + QString(64, 'a')},
            {"browser_download_url", "https://github.com/nicoverbruggen/kobalt/releases/download/"
                                     + tag + "/Kobalt-qt5.zip"}};
        return QJsonObject{{"tag_name", tag}, {"published_at", date}, {"draft", draft},
                           {"assets", QJsonArray{asset}}};
    };
    const auto json = QJsonDocument(QJsonArray{
        entry("v1.0-beta.9", "2026-11-20T20:00:00Z", false),
        entry("nightly", "2026-11-23T20:00:00Z", false),
        entry("v1.0-beta.10", "2026-11-22T20:00:00Z", false),
        entry("v1.0", "2026-11-23T20:00:00Z", true)}).toJson();
    check(installer::readReleases(json).qt5.release.value().tag == "v1.0-beta.10", "Selected the wrong release");
    const auto missing = installer::readReleases(json).qt6;
    check(!missing.release && missing.error.isEmpty(), "Misreported an absent package");
    auto mixed = entry("v1.0", "2026-11-24T20:00:00Z", false);
    auto assets = mixed.value("assets").toArray();
    auto broken = assets.first().toObject();
    broken["name"] = "Kobalt-qt6.zip";
    assets.append(broken);
    mixed["assets"] = assets;
    const auto releases = installer::readReleases(QJsonDocument(QJsonArray{mixed}).toJson());
    check(releases.qt5.release && !releases.qt6.release && !releases.qt6.error.isEmpty(),
          "Invalid Qt 6 metadata hid the valid Qt 5 release or its own error");
    rejects([] { installer::readReleases("invalid"); }, "Accepted an invalid release list");
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        if (app.arguments().size() == 2 && app.arguments().at(1) == "--discover") {
            const auto devices = installer::findDevices();
            check(devices.size() == 2 && devices.at(0).qtMajor != devices.at(1).qtMajor,
                  "Expected two mounted Kobo fixture drives, one for each target");
        } else if (app.arguments().size() == 3) {
            const auto firmware = app.arguments().at(1);
            QTemporaryDir fixture;
            check(fixture.isValid(), "Could not create the fake Kobo");
            put(fixture.path(), ".kobo/version", "fixture,," + firmware.toUtf8() + ",,,fixture-model\n");
            const auto device = installer::readDevice(fixture.path());
            const auto packagePath = app.arguments().at(2);
            QString tag = "v1.0-beta.10";
            if (packagePath == "--download") {
                const auto releases = installer::readReleases(installer::fetchReleases());
                const auto &target = device.qtMajor == 5 ? releases.qt5 : releases.qt6;
                if (!target.release)
                    throw std::runtime_error(target.error.isEmpty() ? "No release for this Kobo"
                                                                    : target.error.toStdString());
                const auto &release = *target.release;
                tag = release.tag;
                installer::downloadAndInstall(device, release,
                        [](const auto &step, int percent) {
                            qInfo("%3d%% %s", percent, qUtf8Printable(step));
                        });
            } else {
                const auto zip = read(packagePath);
                tag = packageTag(zip);
                installer::install(device, { tag, {}, digest(zip), zip.size() }, zip,
                                   [](const auto &, int) {});
            }
            check(QFileInfo::exists(fixture.filePath(device.qtMajor == 5 ? qt5 : qt6)),
                  "Did not queue the release update on the fixture");
            qInfo("Installed %s to an isolated fake Kobo", qUtf8Printable(tag));
        } else {
            fixtureTests();
            versionAndRemovalTest();
            releaseLayoutTest();
            discoveryTest();
            releaseTest();
        }
        return 0;
    } catch (const std::exception &error) {
        qCritical("%s", error.what());
        return 1;
    }
}
