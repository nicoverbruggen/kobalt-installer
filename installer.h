#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>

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

    bool operator==(const Device &other) const
    {
        return root == other.root && identity == other.identity && kobalt == other.kobalt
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

// Reports the current step and the overall progress from 0 to 100.
using Progress = std::function<void(const QString &step, int percent)>;

Device readDevice(const QString &root);
QList<Device> detectDevices(const QStringList &roots);
QList<Device> findDevices(const QString &manualRoot = {});
ReleaseChange releaseChange(const QString &installed, const QString &available);
void queueRemoval(const Device &device);
Release selectRelease(const QByteArray &json, int qtMajor);
void install(const Device &device, const Release &release, const QByteArray &zip,
             const Progress &progress);
QByteArray fetchReleases();
void downloadAndInstall(const Device &device, const Release &release, const Progress &progress);
}
