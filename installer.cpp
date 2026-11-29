#include "installer.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStorageInfo>
#include <QTimer>
#include <QVariant>

#include <miniz.h>

#ifdef Q_OS_WIN
#  include <qt_windows.h>
#endif

#include <array>
#include <filesystem>
#include <optional>
#include <stdexcept>

namespace installer {
namespace {
constexpr qsizetype maxDownload = 128 * 1024 * 1024;
// Shares of the progress bar. The download is the slow step on most connections.
constexpr int downloadedPercent = 60;
constexpr int checkedPercent = 65;
const QString assetsPath = ".adds/kobalt/assets/";
const QString manifestPath = assetsPath + "manifest.json";
const QString markerPath = ".kobo/version";
const QString removalMarker = ".adds/kobalt/uninstall";
// Beta 11 and later install a release, with its own removal marker. The reader
// copies the old profile into userdata/ on its first start.
const QString releasePath = ".adds/kobalt/releases/current/";
const QString releaseManifest = releasePath + "manifest.json";
const QString releaseMarker = ".adds/kobalt/releases/uninstall";
const QString profilePath = ".adds/kobalt/userdata";

[[noreturn]] void fail(const QString &message)
{
    throw std::runtime_error(message.toUtf8().toStdString());
}

QByteArray sha256(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

bool validRelativePath(const QString &relative)
{
    static const QRegularExpression component(R"(^[a-zA-Z0-9._+ -]+$)");
    static const QRegularExpression reserved(
            R"(^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$))",
            QRegularExpression::CaseInsensitiveOption);
    for (const auto &part : relative.split('/')) {
        if (!component.match(part).hasMatch() || part.startsWith(' ') || part.endsWith(' ')
            || part.endsWith('.') || reserved.match(part).hasMatch())
            return false;
    }
    return true;
}

QString devicePath(const QString &root, const QString &relative)
{
    if (!validRelativePath(relative))
        fail("Invalid path in the package: " + relative);
    QString path = root;
    for (const auto &component : relative.split('/')) {
        path = QDir(path).filePath(component);
        const QFileInfo info(path);
        if (info.isSymLink() || info.isJunction())
            fail("The Kobo contains a linked path: " + relative);
    }
    return path;
}

KobaltState kobaltState(const QString &root)
{
    const auto hasFile = [&](const QString &path) {
        return QFileInfo(devicePath(root, path)).isFile();
    };
    const bool installed = hasFile(removalMarker) || hasFile(releaseMarker);
    if (hasFile(".adds/kobalt/uninstall-now")
        || (!installed && (hasFile(".adds/kobalt/.initialized")
                           || hasFile(".adds/.kobalt.initialized"))))
        return KobaltState::RemovalPending;
    return installed ? KobaltState::Installed : KobaltState::Missing;
}

QByteArray marker(const QString &root)
{
    QFile file(devicePath(root, markerPath));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4096)
        fail("This folder does not have a Kobo version file. Select the Kobo drive itself.");
    return file.readAll();
}

QString systemPath(int qtMajor)
{
    return qtMajor == 5 ? ".kobo/KoboRoot.tgz" : ".kobo/Kobo.tgz";
}

bool hasPendingUpdate(const QString &root)
{
    return QFileInfo::exists(devicePath(root, systemPath(5)))
            || QFileInfo::exists(devicePath(root, systemPath(6)));
}

void requireNoPendingUpdate(const QString &root)
{
    if (hasPendingUpdate(root))
        fail("An update is already on the Kobo. Eject it, let the update finish, then reconnect.");
}

QString readVersion(const QString &root, const QString &relative, const QString &key)
{
    QFile file(devicePath(root, relative));
    constexpr qint64 limit = 128 * 1024;
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly) || file.size() > limit)
        return {};
    const auto json = file.read(limit + 1);
    if (json.size() > limit)
        return {};
    const auto version = QJsonDocument::fromJson(json).object().value(key).toString().trimmed();
    return version.size() <= 80 ? version : QString();
}

std::optional<std::array<qint64, 5>> versionParts(const QString &version)
{
    static const QRegularExpression pattern(
            R"(^v?(\d+)\.(\d+)(?:\.(\d+))?(?:-(alpha|beta|rc)\.(\d+))?$)",
            QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(version);
    if (!match.hasMatch())
        return std::nullopt;

    const auto stage = match.captured(4).toLower();
    const int rank = stage == "alpha" ? 0 : stage == "beta" ? 1 : stage == "rc" ? 2 : 3;
    std::array<qint64, 5> parts{0, 0, 0, rank, 0};
    for (const int capture : {1, 2, 3, 5}) {
        const auto number = match.captured(capture);
        if (number.isEmpty())
            continue;
        bool ok = false;
        parts[capture - 1] = number.toLongLong(&ok);
        if (!ok)
            return std::nullopt;
    }
    return parts;
}

void verifyDevice(const Device &device)
{
    if (QDir(device.root).canonicalPath() != device.root
        || sha256(marker(device.root)) != device.identity)
        fail("The selected Kobo changed. Reconnect it and select its drive again.");
}

class Zip
{
public:
    explicit Zip(const QByteArray &bytes)
    {
        if (!mz_zip_reader_init_mem(&archive, bytes.constData(), bytes.size(), 0))
            fail("The downloaded package could not be opened as a ZIP.");
    }

    ~Zip() { mz_zip_reader_end(&archive); }

    QHash<QString, mz_zip_archive_file_stat> files()
    {
        QHash<QString, mz_zip_archive_file_stat> files;
        QSet<QString> seen;
        const auto count = mz_zip_reader_get_num_files(&archive);
        if (count > 3000)
            fail("The package contains too many files.");
        quint64 size = 0;
        for (mz_uint index = 0; index < count; ++index) {
            mz_zip_archive_file_stat info{};
            if (!mz_zip_reader_file_stat(&archive, index, &info) || !info.m_is_supported
                || mz_zip_reader_get_filename(&archive, index, nullptr, 0) > sizeof(info.m_filename)
                || ((info.m_external_attr >> 16) & 0170000) == 0120000)
                fail("The package contains an unsupported ZIP entry.");
            auto path = QString::fromUtf8(info.m_filename);
            if (info.m_is_directory && path.endsWith('/'))
                path.chop(1);
            const auto folded = path.toCaseFolded();
            if (!validRelativePath(path) || seen.contains(folded))
                fail("The package contains an invalid or duplicate path: " + path);
            seen.insert(folded);
            if (info.m_is_directory)
                continue;
            if (info.m_uncomp_size > maxDownload || size + info.m_uncomp_size > maxDownload)
                fail("The unpacked package is too large.");
            size += info.m_uncomp_size;
            files.insert(path, info);
        }
        return files;
    }

    QByteArray read(const mz_zip_archive_file_stat &info)
    {
        QByteArray bytes(qsizetype(info.m_uncomp_size), Qt::Uninitialized);
        if (!mz_zip_reader_extract_to_mem(&archive, info.m_file_index, bytes.data(), bytes.size(), 0))
            fail("The package contains a damaged ZIP entry.");
        return bytes;
    }

private:
    mz_zip_archive archive{};
};

struct File
{
    QString path;
    QByteArray bytes;
};

// Beta 11 and later: the payload under releases/current/package, listed with
// sizes and checksums in releases/current/manifest.json. Copy the payload first,
// then the version and manifest, and the firmware update file last.
enum class Layout { Legacy, Release };

struct Package
{
    Layout layout;
    QList<File> files;
    File firmware;
};

Package releaseFiles(const Release &release, Zip &zip,
                         QHash<QString, mz_zip_archive_file_stat> &entries, int qtMajor)
{
    const auto system = systemPath(qtMajor);
    const auto versionPath = releasePath + "version";
    if (!entries.contains(versionPath) || !entries.contains(system))
        fail("The package is missing its version or firmware update file.");
    const auto manifestBytes = zip.read(entries.take(releaseManifest));
    const auto versionBytes = zip.read(entries.take(versionPath));
    const auto update = zip.read(entries.take(system));
    const auto manifest = QJsonDocument::fromJson(manifestBytes).object();
    const auto payload = manifest.value("files").toObject();
    const auto version = QString::fromUtf8(versionBytes).trimmed();
    if (manifest.value("format").toInt() != 1
        || manifest.value("product").toString() != "kobalt-kobo"
        || manifest.value("target").toString() != QString("qt%1").arg(qtMajor)
        || manifest.value("tag").toString() != release.tag || version != release.tag
        || !payload.contains("libraries/kobalt.so") || !payload.contains("assets/manifest.json")
        || !update.startsWith(QByteArray::fromHex("1f8b")))
        fail("The release package has an invalid manifest or update file.");

    QList<File> output;
    for (auto it = payload.begin(); it != payload.end(); ++it) {
        const auto path = releasePath + "package/" + it.key();
        if (!validRelativePath(it.key()) || !entries.contains(path))
            fail("The package is missing a file: " + it.key());
        auto data = zip.read(entries.take(path));
        const auto item = it.value().toObject();
        if (data.size() != item.value("size").toInteger(-1)
            || sha256(data) != item.value("sha256").toString().toLatin1())
            fail("The package contains a damaged file: " + it.key());
        output.append({ path, std::move(data) });
    }
    if (!entries.isEmpty())
        fail("The package contains files outside its release manifest.");
    output.append({ versionPath, versionBytes });
    output.append({ releaseManifest, manifestBytes });
    return { Layout::Release, std::move(output), { system, update } };
}

Package packageFiles(const Release &release, const QByteArray &bytes, int qtMajor)
{
    if (bytes.size() != release.size || sha256(bytes) != release.digest)
        fail("The download did not match GitHub’s SHA-256 checksum.");

    Zip zip(bytes);
    auto entries = zip.files();
    const auto system = systemPath(qtMajor);
    if (entries.contains(releaseManifest))
        return releaseFiles(release, zip, entries, qtMajor);
    if (!entries.contains(manifestPath) || !entries.contains(system))
        fail("The package is missing the asset manifest or firmware update file.");
    const auto manifestBytes = zip.read(entries.take(manifestPath));
    const auto update = zip.read(entries.take(system));
    const auto manifest = QJsonDocument::fromJson(manifestBytes).object();
    const auto files = manifest.value("files").toArray();
    if (manifest.value("schema").toInt() != 1 || manifest.value("version").toString() != release.tag
        || files.isEmpty() || !update.startsWith(QByteArray::fromHex("1f8b")))
        fail("The release package has an invalid manifest or update file.");

    QList<File> output;
    for (const auto &value : files) {
        const auto asset = value.toObject();
        const auto relative = asset.value("path").toString();
        const auto path = assetsPath + relative;
        if (!validRelativePath(relative) || !entries.contains(path))
            fail("The package is missing an asset: " + relative);
        auto data = zip.read(entries.take(path));
        if (data.size() != asset.value("size").toInteger(-1)
            || sha256(data) != asset.value("sha256").toString().toLatin1())
            fail("The package contains a damaged asset: " + relative);
        output.append({ path, std::move(data) });
    }

    if (!entries.isEmpty())
        fail("The package contains files outside its asset manifest.");
    output.append({ manifestPath, manifestBytes });
    return { Layout::Legacy, std::move(output), { system, update } };
}

QByteArray get(QNetworkAccessManager &network, const QUrl &url, qsizetype limit,
               const std::function<void(qsizetype)> &received = {})
{
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Kobalt-Installer");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto *reply = network.get(request);
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QByteArray bytes;
    bool oversized = false;
    const auto read = [&] {
        if (reply->bytesAvailable() > limit - bytes.size()) {
            oversized = true;
            reply->abort();
        } else {
            bytes.append(reply->readAll());
            if (received)
                received(bytes.size());
        }
    };
    QObject::connect(reply, &QIODevice::readyRead, &loop, read);
    deadline.start(180000);
    if (!reply->isFinished())
        loop.exec();
    if (!oversized && reply->error() == QNetworkReply::NoError)
        read();
    const auto error = reply->error();
    const auto message = reply->errorString();
    reply->deleteLater();
    if (oversized)
        fail("The server sent a larger download than expected.");
    if (error != QNetworkReply::NoError)
        fail("Could not download from GitHub. " + message);
    return bytes;
}
}

UnsupportedFirmware::UnsupportedFirmware(const QString &firmware, const QString &minimum)
    : std::runtime_error(("Kobalt does not support this Kobo firmware: " + firmware).toUtf8().toStdString())
    , firmware(firmware)
    , minimum(minimum)
{
}

Device readDevice(const QString &root)
{
    const auto canonical = QDir(root).canonicalPath();
    if (root.isEmpty() || canonical.isEmpty())
        fail("Connect the Kobo and select its drive.");
    const auto bytes = marker(canonical);
    const auto fields = QString::fromUtf8(bytes).trimmed().split(',');
    if (fields.size() < 6 || fields.first().trimmed().isEmpty())
        fail("The Kobo version file is incomplete.");
    const auto firmware = fields[2].trimmed();
    static const QRegularExpression version(R"(^(4|5|6)\.([0-9]+)\.([0-9]+)(?:\.[0-9]+)*$)");
    const auto match = version.match(firmware);
    const int major = match.captured(1).toInt();
    const int minor = match.captured(2).toInt();
    if (!match.hasMatch() || (major == 4 && (minor < 38
            || (minor == 38 && match.captured(3).toInt() < 21908))) || (major == 5 && minor < 18)) {
        static const QRegularExpression older(R"(^[1-4]\.)");
        throw UnsupportedFirmware(firmware, major == 5 ? "5.18"
                : older.match(firmware).hasMatch() ? "4.38.21908" : QString());
    }
    const auto state = kobaltState(canonical);
    QString installed;
    bool versionFromBoot = false;
    if (state == KobaltState::Installed) {
        // Beta 11 records its boot in userdata/; older betas in the folder itself.
        installed = readVersion(canonical, profilePath + "/last-boot.json", "kobalt_version");
        if (installed.isEmpty())
            installed = readVersion(canonical, ".adds/kobalt/last-boot.json", "kobalt_version");
        versionFromBoot = !installed.isEmpty();
        if (!versionFromBoot)
            installed = readVersion(canonical, releaseManifest, "tag");
        if (installed.isEmpty())
            installed = readVersion(canonical, manifestPath, "version");
    }
    return {canonical, firmware, sha256(bytes), major == 4 ? 5 : 6, state,
            installed, versionFromBoot, hasPendingUpdate(canonical)};
}

QList<Device> detectDevices(const QStringList &roots, QList<Unsupported> *unsupported)
{
    QList<Device> devices;
    QSet<QString> seen;
    for (const auto &root : roots) {
        try {
            auto device = readDevice(root);
            if (!seen.contains(device.root)) {
                seen.insert(device.root);
                devices.append(std::move(device));
            }
        } catch (const UnsupportedFirmware &error) {
            const auto canonical = QDir(root).canonicalPath();
            if (unsupported && !seen.contains(canonical)) {
                seen.insert(canonical);
                unsupported->append({canonical, error.firmware, error.minimum});
            }
        } catch (const std::runtime_error &) {
            // Other mounted volumes do not have a supported Kobo firmware.
        }
    }
    return devices;
}

QList<Device> findDevices(const QString &manualRoot, QList<Unsupported> *unsupported)
{
    QStringList roots;
    for (const auto &volume : QStorageInfo::mountedVolumes()) {
        if (!volume.isReady() || volume.isReadOnly() || volume.isRoot())
            continue;
        const auto root = volume.rootPath();
#ifdef Q_OS_MACOS
        if (!root.startsWith("/Volumes/"))
            continue;
#elif defined(Q_OS_WIN)
        const auto nativeRoot = QDir::toNativeSeparators(root).toStdWString();
        const auto type = GetDriveTypeW(nativeRoot.c_str());
        // Some USB storage reports itself as a fixed disk.
        if (type != DRIVE_REMOVABLE && type != DRIVE_FIXED)
            continue;
#elif defined(Q_OS_LINUX)
        if (!root.startsWith("/run/media/") && !root.startsWith("/media/")
            && !root.startsWith("/mnt/") && !root.startsWith("/var/mnt/"))
            continue;
#endif
        roots.append(root);
    }
    roots.sort();
    if (!manualRoot.isEmpty())
        roots.append(manualRoot);
    return detectDevices(roots, unsupported);
}

ReleaseChange releaseChange(const QString &installed, const QString &available)
{
    const auto from = versionParts(installed);
    const auto to = versionParts(available);
    if (!from || !to)
        return ReleaseChange::Unknown;
    if (*from < *to)
        return ReleaseChange::Upgrade;
    if (*from > *to)
        return ReleaseChange::Downgrade;
    return ReleaseChange::Reinstall;
}

void queueRemoval(const Device &device)
{
    verifyDevice(device);
    QLockFile lock(devicePath(device.root, ".kobalt-install.lock"));
    if (!lock.tryLock())
        fail("Another installer is using this Kobo, or the drive is not writable.");
    requireNoPendingUpdate(device.root);
    if (kobaltState(device.root) != KobaltState::Installed)
        fail("No active Kobalt installation was found on this Kobo.");
    // Clear the old marker before the release marker, as the website does.
    for (const auto &path : { removalMarker, releaseMarker }) {
        verifyDevice(device);
        QFile markerFile(devicePath(device.root, path));
        if (markerFile.exists() && !markerFile.remove())
            fail("Could not queue Kobalt removal. " + markerFile.errorString());
    }
}

namespace {
struct ReleaseSearch
{
    Releases results;
    QDateTime latest5, latest6;
};

qsizetype readReleasePage(const QByteArray &json, ReleaseSearch &search)
{
    const auto document = QJsonDocument::fromJson(json);
    if (!document.isArray())
        fail("GitHub returned an invalid release list.");
    const QString download = "https://github.com/nicoverbruggen/kobalt/releases/download/";
    static const QRegularExpression tagPattern(R"(^v\d+\.\d+(?:\.\d+)?(?:-(?:alpha|beta|rc)\.\d+)?$)",
                                               QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression digestPattern("^sha256:[0-9a-f]{64}$");
    for (const auto &value : document.array()) {
        const auto entry = value.toObject();
        const auto tag = entry.value("tag_name").toString();
        const auto published = QDateTime::fromString(entry.value("published_at").toString(), Qt::ISODate);
        if (entry.value("draft").toBool() || !tagPattern.match(tag).hasMatch()
            || !published.isValid())
            continue;
        for (const auto &value : entry.value("assets").toArray()) {
            const auto asset = value.toObject();
            const auto name = asset.value("name").toString();
            const bool qt5 = name == "Kobalt-qt5.zip";
            if ((!qt5 && name != "Kobalt-qt6.zip") || asset.value("state").toString() != "uploaded")
                continue;
            auto &result = qt5 ? search.results.qt5 : search.results.qt6;
            auto &latest = qt5 ? search.latest5 : search.latest6;
            if (latest.isValid() && published <= latest)
                continue;
            const auto digest = asset.value("digest").toString();
            const auto url = download + tag + '/' + name;
            const auto size = asset.value("size").toInteger();
            if (asset.value("browser_download_url").toString() != url
                || !digestPattern.match(digest).hasMatch() || size <= 0 || size > maxDownload)
                result = { {}, "GitHub did not provide valid download details for " + name + '.' };
            else
                result = { Release{tag, QUrl(url), digest.mid(7).toLatin1(), qsizetype(size), published}, {} };
            latest = published;
        }
    }
    return document.array().size();
}
}

Releases readReleases(const QByteArray &json)
{
    ReleaseSearch search;
    readReleasePage(json, search);
    return search.results;
}

void install(const Device &device, const Release &release, const QByteArray &zip,
             const Progress &progress)
{
    progress("Checking the download…", downloadedPercent);
    const auto package = packageFiles(release, zip, device.qtMajor);
    verifyDevice(device);
    QLockFile lock(devicePath(device.root, ".kobalt-install.lock"));
    if (!lock.tryLock())
        fail("Another installer is using this Kobo, or the drive is not writable.");

    requireNoPendingUpdate(device.root);
    const auto current = readDevice(device.root);
    if (current.kobalt == KobaltState::RemovalPending)
        fail("Kobalt removal is pending. Eject the Kobo, let it finish, then reconnect.");
    if (releaseChange(current.installedVersion, release.tag) == ReleaseChange::Downgrade)
        fail("The Kobo already has a newer Kobalt version.");
    const auto exists = [&](const QString &path) {
        return QFileInfo::exists(devicePath(device.root, path));
    };
    if (exists(".adds/kobalt/releases/.trial"))
        fail("Kobalt is finishing an update. Eject the Kobo, open a book in Kobalt, then reconnect.");
    const bool releaseLayout = package.layout == Layout::Release;
    const bool migrated = exists(profilePath) || exists(releaseMarker);
    if (!releaseLayout && migrated)
        fail("This Kobalt version cannot use the reading data on this Kobo.");
    if (releaseLayout && !migrated) {
        // Kobalt copies this profile on its first start. The database must be complete.
        for (const auto &sidecar : { "-wal", "-shm", "-journal" }) {
            if (exists(".adds/kobalt/kobalt.sqlite" + QString(sidecar)))
                fail("Kobalt's database is still open. Open and close a book in Kobalt, "
                     "then reconnect.");
        }
    }

    devicePath(device.root, package.firmware.path);
    qint64 required = package.firmware.bytes.size();
    for (const auto &file : package.files) {
        required += file.bytes.size();
        devicePath(device.root, file.path);
    }
    // Query the selected path directly so macOS resolves APFS firmlinks.
    std::error_code spaceError;
    const auto space = std::filesystem::space(
            std::filesystem::u8path(device.root.toUtf8().toStdString()), spaceError);
    if (!spaceError && space.available < quint64(required))
        fail("The Kobo drive does not have enough free space.");

    const auto copying = "Copying Kobalt " + release.tag + "… Keep your Kobo connected.";
    progress(copying, checkedPercent);
    qint64 written = 0;
    int reported = checkedPercent;
    const auto copy = [&](const File &file) {
        verifyDevice(device);
        const auto path = devicePath(device.root, file.path);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            fail("Could not create folders on the Kobo for " + file.path + '.');
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) || output.write(file.bytes) != file.bytes.size()
            || !output.commit())
            fail("Could not copy " + file.path + " to the Kobo. " + output.errorString());
        written += file.bytes.size();
        const int percent = required > 0
                ? checkedPercent + int(written * (100 - checkedPercent) / required) : 100;
        if (percent != reported)
            progress(copying, reported = percent);
    };
    for (const auto &file : package.files)
        copy(file);
    requireNoPendingUpdate(device.root);
    copy(package.firmware);
}

Releases fetchReleases()
{
    QNetworkAccessManager network;
    ReleaseSearch search;
    for (int page = 1; ; ++page) {
        const QUrl url(QString("https://api.github.com/repos/nicoverbruggen/kobalt/releases?per_page=30&page=%1").arg(page));
        if (readReleasePage(get(network, url, 4 * 1024 * 1024), search) < 30)
            return search.results;
    }
}

void downloadAndInstall(const Device &device, const Release &release, const Progress &progress)
{
    QNetworkAccessManager network;
    const auto downloading = "Downloading Kobalt " + release.tag + "…";
    progress(downloading, 0);
    constexpr qsizetype megabyte = 1000 * 1000;
    const auto total = (release.size + megabyte / 2) / megabyte;
    qsizetype reported = 0;
    const auto zip = get(network, release.url, release.size, [&](qsizetype received) {
        const auto megabytes = received / megabyte;
        if (megabytes == reported)
            return;
        reported = megabytes;
        progress(QString("%1 %2 of %3 MB").arg(downloading).arg(megabytes).arg(total),
                 int(qint64(received) * downloadedPercent / release.size));
    });
    install(device, release, zip, progress);
}
}
