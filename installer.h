#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <optional>
#include <stdexcept>

namespace installer {
enum class KobaltState { Missing, Installed, RemovalPending };
enum class ReleaseChange { Unknown, Upgrade, Reinstall, Downgrade };

struct Device
{
    QString root;
    QString firmware;
    QByteArray identity;
    int qtMajor;
    KobaltState kobalt;
    QString installedVersion;
    bool versionFromBoot;
    bool pendingUpdate;

    bool sameDrive(const Device &other) const
    {
        return root == other.root && identity == other.identity;
    }

    bool operator==(const Device &other) const
    {
        return sameDrive(other) && kobalt == other.kobalt
                && installedVersion == other.installedVersion && versionFromBoot == other.versionFromBoot
                && pendingUpdate == other.pendingUpdate;
    }
};

struct Release
{
    QString tag;
    QUrl url;
    QByteArray digest;
    qsizetype size;
    QDateTime published;
};

// A connected Kobo that runs firmware Kobalt cannot be installed on.
struct Unsupported
{
    QString root;
    QString firmware;
    // The oldest supported firmware in the same line. Empty when there is none.
    QString minimum;

    bool operator==(const Unsupported &other) const
    {
        return root == other.root && firmware == other.firmware && minimum == other.minimum;
    }
};

class UnsupportedFirmware : public std::runtime_error
{
public:
    UnsupportedFirmware(const QString &firmware, const QString &minimum);

    QString firmware;
    QString minimum;
};

// Reports the current step and the overall progress from 0 to 100.
using Progress = std::function<void(const QString &step, int percent)>;

Device readDevice(const QString &root);
QList<Device> detectDevices(const QStringList &roots, QList<Unsupported> *unsupported = nullptr);
QList<Device> findDevices(const QString &manualRoot = {}, QList<Unsupported> *unsupported = nullptr);
ReleaseChange releaseChange(const QString &installed, const QString &available);
void queueRemoval(const Device &device);
struct ReleaseResult
{
    std::optional<Release> release;
    QString error;
};

struct Releases
{
    ReleaseResult qt5;
    ReleaseResult qt6;
};

Releases readReleases(const QByteArray &json);
void install(const Device &device, const Release &release, const QByteArray &zip,
             const Progress &progress);
QByteArray fetchReleases();
void downloadAndInstall(const Device &device, const Release &release, const Progress &progress);
}
