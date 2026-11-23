#include "installer.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QPainter>
#include <QPalette>
#include <QStyleHints>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>

namespace {
struct Releases
{
    std::optional<installer::Release> qt5;
    std::optional<installer::Release> qt6;
};

Releases readReleases(const QByteArray &json)
{
    Releases result;
    for (const int target : {5, 6}) {
        try {
            (target == 5 ? result.qt5 : result.qt6) = installer::selectRelease(json, target);
        } catch (const std::runtime_error &) {
            // A release can publish packages for only one firmware family.
        }
    }
    return result;
}

bool registerFonts(QApplication &app)
{
    bool loaded = true;
    for (const auto *file : {"IBMPlexSans-Regular.ttf", "IBMPlexMono-Regular.ttf",
                             "InstrumentSerif-Regular.ttf", "InstrumentSerif-Italic.ttf"}) {
        if (QFontDatabase::addApplicationFont(QString(":/assets/fonts/") + file) < 0)
            loaded = false;
    }
    QFont sans("IBM Plex Sans");
    sans.setPixelSize(15);
    app.setFont(sans);
    return loaded;
}

QFont brandFont(int size, bool italic = false)
{
    QFont font("Instrument Serif");
    font.setPixelSize(size);
    font.setItalic(italic);
    return font;
}

QFont captionFont()
{
    QFont font("IBM Plex Mono");
    font.setPixelSize(11);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0.66);
    return font;
}

void applyTheme(QApplication &app)
{
    const bool dark = app.styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    const QColor paper(dark ? Qt::black : Qt::white);
    const QColor ink(dark ? "#ffffff" : "#171715");
    const QColor secondary(dark ? "#cccccc" : "#595955");
    const QColor outline(dark ? "#bbbbbb" : "#a5a5a5");
    const QColor divider(dark ? "#666666" : "#d3d3d3");
    const QColor wash(dark ? "#333333" : "#dddddd");
    auto palette = app.palette();
    palette.setColor(QPalette::Window, paper);
    palette.setColor(QPalette::Base, paper);
    palette.setColor(QPalette::WindowText, ink);
    palette.setColor(QPalette::Text, ink);
    palette.setColor(QPalette::Button, paper);
    palette.setColor(QPalette::ButtonText, ink);
    palette.setColor(QPalette::Highlight, ink);
    palette.setColor(QPalette::HighlightedText, paper);
    for (const auto role : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
        palette.setColor(QPalette::Disabled, role, QColor("#999999"));
    app.setPalette(palette);
    app.setStyleSheet(QString(
            "QWidget#versionRule { background-color: %4; }"
            "QLabel#detail { color: %2; }"
            "QPushButton { background: %3; color: %4; padding: 0 16px; border: 1px solid %5; border-radius: 6px; }"
            "QPushButton:hover, QPushButton:focus { border: 2px solid %4; }"
            "QPushButton#quiet { border: 1px solid transparent; padding: 0; font-size: 13px; color: %4; text-decoration: underline; }"
            "QPushButton#quiet:focus, QPushButton#quiet:hover { border-color: %5; }"
            "QPushButton#install { background: %4; color: %3; border: 1px solid %4; padding: 0 15px; border-radius: 5px; }"
            "QPushButton#install:hover, QPushButton#install:focus { border: 2px solid %5; }"
            "QPushButton#install:disabled { background: %6; color: %2; border-color: %6; }"
            "QComboBox { background: %3; color: %4; padding: 0 12px; "
            "border: 1px solid %5; border-radius: 6px; combobox-popup: 0; }"
            "QComboBox:focus { border-color: %4; }"
            "QComboBox:disabled { border-color: %1; color: %2; }"
            "QComboBox::drop-down { width: 36px; border: none; }"
            "QComboBox::down-arrow { image: none; }"
            "QListView#driveOptions { background: %3; color: %4; border: 1px solid %5; "
            "padding: 0; outline: none; selection-background-color: %4; selection-color: %3; }"
            "QListView#driveOptions::item { min-height: 38px; padding: 0 12px; "
            "border-bottom: 1px solid %1; }"
            "QListView#driveOptions::item:selected { background: %4; color: %3; }"
            "QProgressBar { background: %6; border: none; }"
            "QProgressBar::chunk { background: %4; }")
            .arg(divider.name(), secondary.name(), paper.name(), ink.name(), outline.name(), wash.name()));
}

class BookSpine final : public QWidget
{
public:
    BookSpine() { setFixedWidth(76); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = palette().color(QPalette::WindowText);
        const auto paper = palette().color(QPalette::Window);
        painter.fillRect(rect(), ink);
        for (int i = 0; i < 6; ++i)
            painter.fillRect(26, 24 + 5 * i, i == 5 ? 17 : 24, 3, paper);
        painter.translate(width() / 2.0, height() - 24);
        painter.rotate(-90);
        painter.setPen(paper);
        painter.setFont(brandFont(36));
        painter.drawText(QRectF(0, -28, 160, 56), Qt::AlignLeft | Qt::AlignVCenter, "Kobalt");
    }
};

class DevicePicker final : public QComboBox
{
public:
    DevicePicker()
    {
        auto *options = new QListView(this);
        options->setObjectName("driveOptions");
        options->setUniformItemSizes(true);
        options->setTextElideMode(Qt::ElideMiddle);
        setView(options);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QComboBox::paintEvent(event);
        if (!isEnabled() || count() < 2)
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(palette().color(QPalette::Text), 1.5, Qt::SolidLine, Qt::RoundCap,
                            Qt::RoundJoin));
        const QPointF center(width() - 18, height() / 2.0);
        const QPointF chevron[] = {center + QPointF(-4, -2), center + QPointF(0, 2),
                                   center + QPointF(4, -2)};
        painter.drawPolyline(chevron, 3);
    }
};

class WizardPage final : public QWidget
{
public:
    explicit WizardPage(const QString &text = {})
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        title = new QLabel(text);
        title->setTextFormat(Qt::PlainText);
        title->setWordWrap(true);
        title->setFont(brandFont(42));
        layout->addWidget(title);
        layout->addSpacing(9);
        body = new QVBoxLayout;
        body->setSpacing(0);
        layout->addLayout(body);
        layout->addStretch();
        navigation = new QHBoxLayout;
        navigation->setSpacing(10);
        navigation->addStretch();
        layout->addLayout(navigation);
    }

    void addAction(QPushButton *button, bool leading = false)
    {
        button->setMinimumHeight(36);
        if (leading)
            navigation->insertWidget(0, button);
        else
            navigation->addWidget(button);
    }

    QLabel *title;
    QVBoxLayout *body;

private:
    QHBoxLayout *navigation;
};

class Window : public QWidget
{
public:
    Window(bool testMode, const QStringList &testDrives, const QByteArray &testReleases)
    {
        setWindowTitle("Kobalt Installer");
        setFixedSize(468, 426);
        auto *spread = new QHBoxLayout(this);
        spread->setContentsMargins(0, 0, 0, 0);
        spread->setSpacing(0);
        spread->addWidget(new BookSpine);
        auto *layout = new QVBoxLayout;
        spread->addLayout(layout, 1);
        layout->setContentsMargins(18, 24, 18, 24);
        layout->setSpacing(0);
        heading = new QLabel("KOBO INSTALLER");
        heading->setFont(captionFont());
        layout->addWidget(heading);
        layout->addSpacing(3);

        pages = new QStackedWidget;
        auto *setup = new WizardPage;
        deviceName = setup->title;
        auto *form = setup->body;
        selector = new DevicePicker;
        selector->setAccessibleName("Kobo drive");
        selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        selector->setMinimumHeight(38);
        auto *deviceDetails = new QHBoxLayout;
        deviceDetails->setSpacing(8);
        deviceDetails->addWidget(selector, 3);
        firmware = new QLabel;
        firmware->setObjectName("detail");
        deviceDetails->addWidget(firmware, 2);
        form->addLayout(deviceDetails);
        form->addSpacing(22);
        auto *panel = new QHBoxLayout;
        panel->setSpacing(13);
        auto *rule = new QWidget;
        rule->setObjectName("versionRule");
        rule->setFixedWidth(2);
        panel->addWidget(rule);
        auto *versions = new QVBoxLayout;
        panel->addLayout(versions, 1);
        versions->setContentsMargins(0, 5, 0, 5);
        versions->setSpacing(3);
        auto versionRow = [&](QLabel *&label, QLabel *&value) {
            label = new QLabel;
            label->setFont(captionFont());
            label->setObjectName("detail");
            versions->addWidget(label);
            value = new QLabel;
            value->setTextFormat(Qt::PlainText);
            QFont versionFont("IBM Plex Mono");
            versionFont.setPixelSize(14);
            value->setFont(versionFont);
            value->setWordWrap(true);
            versions->addWidget(value);
        };
        versionRow(installedLabel, installedTag);
        versionRow(availableLabel, releaseTag);

        availableLabel->setText("AVAILABLE");

        form->addLayout(panel);
        form->addSpacing(12);

        choose = new QPushButton("Choose folder…");
        choose->setMinimumHeight(36);
        retry = new QPushButton("Retry");
        retry->setMinimumHeight(32);

        status = new QLabel;
        status->setObjectName("detail");
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        auto *notice = new QHBoxLayout;
        notice->addWidget(status, 1);
        notice->addWidget(retry);
        form->addLayout(notice);

        exitButton = new QPushButton("Exit");
        setup->addAction(exitButton, true);
        connect(exitButton, &QPushButton::clicked, this, &QWidget::close);
        back = new QPushButton("< Back");
        setup->addAction(back, true);
        connect(back, &QPushButton::clicked, this, [this] { selector->setCurrentIndex(-1); });
        setup->addAction(choose);
        resume = new QPushButton("Continue");
        setup->addAction(resume);
        connect(resume, &QPushButton::clicked, this, [this] { selector->setCurrentIndex(0); });
        remove = new QPushButton("Remove…");
        remove->setAccessibleName("Remove Kobalt");
        remove->setObjectName("quiet");
        setup->addAction(remove);
        install = new QPushButton("Install Kobalt");
        install->setObjectName("install");
        setup->addAction(install);

        auto *activity = new WizardPage;
        activityTitle = activity->title;
        auto *activityLayout = activity->body;
        progress = new QProgressBar;
        progress->setAccessibleName("Installation progress");
        progress->setTextVisible(false);
        progress->setRange(0, 0);
        progress->setFixedHeight(5);


        activityStatus = new QLabel;
        activityStatus->setTextFormat(Qt::PlainText);
        activityStatus->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        activityStatus->setWordWrap(true);
        activityStatus->setObjectName("detail");
        activityLayout->addWidget(activityStatus);
        activityLayout->addSpacing(22);
        activityLayout->addWidget(progress);
        auto *done = new QPushButton("Done");
        activity->addAction(done);
        connect(done, &QPushButton::clicked, this, [this] {
            pages->setCurrentIndex(0);
            updateSelection();
        });
        doneButton = done;
        pages->addWidget(setup);
        pages->addWidget(activity);
        auto *removal = new WizardPage("Remove Kobalt?");
        auto *removalLayout = removal->body;
        removalTarget = new QLabel;
        removalTarget->setTextFormat(Qt::PlainText);
        removalTarget->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        removalTarget->setWordWrap(true);
        removalLayout->addWidget(removalTarget);
        auto *removalDetails = new QLabel(
                "Kobalt will be removed after you eject this Kobo. Your books and reading data will stay on the device. "
                "Beta 4 and later also keep your settings.");
        removalDetails->setObjectName("detail");
        removalDetails->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        removalDetails->setWordWrap(true);
        removalLayout->addSpacing(22);
        removalLayout->addWidget(removalDetails);
        auto *cancel = new QPushButton("< Back");
        removal->addAction(cancel, true);
        auto *confirm = new QPushButton("Remove Kobalt");
        confirm->setObjectName("install");
        removal->addAction(confirm);
        pages->addWidget(removal);
        connect(remove, &QPushButton::clicked, this, [this] { showRemoval(); });
        connect(cancel, &QPushButton::clicked, this, [this] {
            removalDevice.reset();
            pages->setCurrentIndex(0);
            scan();
        });
        connect(confirm, &QPushButton::clicked, this, [this] {
            if (!busy && removalDevice) {
                auto device = *removalDevice;
                removalDevice.reset();
                runOperation(device, std::nullopt);
            }
        });
        layout->addWidget(pages, 1);

        connect(selector, &QComboBox::currentIndexChanged, this, [this] { updateSelection(); });
        connect(choose, &QPushButton::clicked, this, [this] {
            const auto folder = QFileDialog::getExistingDirectory(this, "Select the Kobo drive",
                                                                  selector->currentData().toString());
            if (!folder.isEmpty())
                select(folder);
        });
        connect(install, &QPushButton::clicked, this, [this] { start(); });
        connect(retry, &QPushButton::clicked, this, [this] { checkReleases(); });
        if (!testReleases.isEmpty())
            releases = readReleases(testReleases);
        QList<installer::Unsupported> blocked;
        const auto found = installer::detectDevices(testDrives, &blocked);
        showDevices(found, blocked);
        if (!testMode) {
            checkReleases();
            connect(&scanTimer, &QTimer::timeout, this, [this] { scan(); });
            scanTimer.start(2000);
            scan();
        }
    }

    void showInstalling()
    {
        activityTitle->setText("Installing Kobalt");
        activityStatus->setText("Preparing the installation.");
        progress->setRange(0, 0);
        doneButton->hide();
        heading->setText("KOBO INSTALLER");
        pages->setCurrentIndex(1);
    }

    void showRemoval()
    {
        const int index = selector->currentIndex();
        if (busy || index < 0 || index >= devices.size())
            return;
        const auto &device = devices.at(index);
        if (device.kobalt != installer::KobaltState::Installed || device.pendingUpdate)
            return;
        removalDevice = device;
        removalTarget->setText(selector->currentText());
        pages->setCurrentIndex(2);
    }

    bool capture(const QString &path, bool openList)
    {
        if (!openList)
            return grab().save(path);
        selector->showPopup();
        QCoreApplication::processEvents();
        return screenGrab(path);
    }

protected:
    void closeEvent(QCloseEvent *event) override
    {
        if (busy)
            event->ignore();
        else
            QWidget::closeEvent(event);
    }

private:
    bool screenGrab(const QString &path)
    {
        auto *popup = QApplication::activePopupWidget();
        if (!popup)
            return false;
        auto image = grab();
        QPainter painter(&image);
        painter.drawPixmap(mapFromGlobal(popup->mapToGlobal(QPoint())), popup->grab());
        painter.end();
        selector->hidePopup();
        return image.save(path);
    }

    void select(const QString &root)
    {
        try {
            auto device = installer::readDevice(root);
            manualRoot = device.root;
            auto current = devices;
            const auto existing = std::find_if(current.begin(), current.end(),
                    [&device](const auto &entry) { return entry.root == device.root; });
            if (existing == current.end())
                current.append(device);
            showDevices(current, unsupported, manualRoot);
        } catch (const installer::UnsupportedFirmware &error) {
            // Later scans include this folder and report its firmware again.
            manualRoot = QDir(root).canonicalPath();
            auto blocked = unsupported;
            const installer::Unsupported entry{manualRoot, error.firmware, error.minimum};
            if (!blocked.contains(entry))
                blocked.append(entry);
            showDevices(devices, blocked);
        } catch (const std::exception &error) {
            status->setText(QString::fromUtf8(error.what()));
        }
    }

    void showDevices(const QList<installer::Device> &found,
                     const QList<installer::Unsupported> &blocked, const QString &prefer = {})
    {
        const bool stayedOnWelcome = selector->currentIndex() < 0 && !devices.isEmpty();
        const auto previous = selector->currentData().toString();
        if (prefer.isEmpty() && found == devices && blocked == unsupported && selector->count() > 0)
            return;
        const auto selected = prefer.isEmpty() ? previous : prefer;
        devices = found;
        unsupported = blocked;
        const QSignalBlocker block(selector);
        selector->clear();
        if (devices.isEmpty())
            selector->addItem("No Kobo detected");
        for (const auto &device : devices) {
            const auto path = QDir::toNativeSeparators(device.root);
            const auto name = QFileInfo(device.root).fileName();
            const bool duplicate = std::count_if(devices.cbegin(), devices.cend(), [&](const auto &entry) {
                return QFileInfo(entry.root).fileName() == name;
            }) > 1;
            selector->addItem(name.isEmpty() || duplicate ? path : name, device.root);
            selector->setItemData(selector->count() - 1, path, Qt::ToolTipRole);
        }
        const int index = selector->findData(selected);
        selector->setCurrentIndex(stayedOnWelcome && prefer.isEmpty() && !devices.isEmpty() ? -1 : std::max(0, index));
        if (!completedRoot.isEmpty() && selector->findData(completedRoot) < 0)
            completedRoot.clear();
        updateSelection();
    }

    std::optional<installer::Release> selectedRelease() const
    {
        const auto index = selector->currentIndex();
        if (index < 0 || index >= devices.size())
            return std::nullopt;
        return devices.at(index).qtMajor == 5 ? releases.qt5 : releases.qt6;
    }

    void checkReleases()
    {
        releaseError.clear();
        updateSelection();
        auto result = std::make_shared<Releases>();
        auto error = std::make_shared<QString>();
        auto *thread = QThread::create([result, error] {
            try {
                *result = readReleases(installer::fetchReleases());
                if (!result->qt5 && !result->qt6)
                    *error = "No Kobo release is available.";
            } catch (const std::exception &failure) {
                *error = QString::fromUtf8(failure.what());
            }
        });
        connect(thread, &QThread::finished, this, [this, result, error] {
            releases = *result;
            releaseError = *error;
            updateSelection();
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }

    void updateSelection()
    {
        const auto root = selector->currentData().toString();
        selector->setEnabled(!busy && devices.size() > 1);
        const auto index = selector->currentIndex();
        const auto *device = root.isEmpty() ? nullptr : &devices.at(index);
        const bool installed = device && device->kobalt == installer::KobaltState::Installed;
        const bool removing = device && device->kobalt == installer::KobaltState::RemovalPending;
        const bool pending = device && device->pendingUpdate;

        const auto selected = selectedRelease();
        const auto change = installed && selected
                ? installer::releaseChange(device->installedVersion, selected->tag)
                : installer::ReleaseChange::Unknown;

        if (!installed)
            install->setText("Install Kobalt");
        else if (change == installer::ReleaseChange::Upgrade)
            install->setText("Upgrade Kobalt");
        else if (change == installer::ReleaseChange::Reinstall)
            install->setText("Reinstall Kobalt");
        else
            install->setText("Update Kobalt");

        auto latest = selected;
        if (!device) {
            latest = releases.qt5;
            if (releases.qt6 && (!latest || releases.qt6->published > latest->published))
                latest = releases.qt6;
        }
        QString target;
        if (latest)
            target = latest->tag;
        else if (!releaseError.isEmpty())
            target = releaseError;
        else if (releases.qt5 || releases.qt6)
            target = "No release is available for this firmware.";
        else
            target = "Checking for the latest release…";

        const bool welcome = device == nullptr;
        const auto *blocked = welcome && devices.isEmpty() && !unsupported.isEmpty()
                ? &unsupported.first() : nullptr;
        heading->setText(welcome && pages->currentIndex() == 0 ? "WELCOME TO KOBALT" : "KOBO INSTALLER");
        exitButton->setVisible(welcome);
        back->setVisible(!welcome);
        choose->setVisible(welcome);
        resume->setVisible(welcome && !devices.isEmpty());
        selector->setVisible(device && devices.size() > 1);
        const auto volume = QFileInfo(root).fileName();
        deviceName->setText(device && devices.size() > 1 ? "Choose your Kobo" : device ? (volume.isEmpty() ? QDir::toNativeSeparators(root) : volume)
                                   : blocked ? "Kobo not supported" : "Connect your Kobo");
        if (device)
            firmware->setText("Firmware " + device->firmware);
        else if (!blocked)
            firmware->setText("Connect over USB, then tap Connect on your Kobo.");
        else if (blocked->minimum.isEmpty())
            firmware->setText("This Kobo runs firmware " + blocked->firmware + ", which Kobalt does not support.");
        else
            firmware->setText("This Kobo runs firmware " + blocked->firmware + ". Kobalt needs "
                              + blocked->minimum + " or later.");
        firmware->setWordWrap(true);

        availableLabel->setContentsMargins(0, installed ? 7 : 0, 0, 0);
        installedLabel->setVisible(installed);
        installedTag->setVisible(installed);
        if (installed) {
            installedLabel->setText(device->versionFromBoot || device->installedVersion.isEmpty()
                                    ? "INSTALLED" : "PACKAGE");
            installedTag->setText(device->installedVersion.isEmpty() ? "Version unknown"
                                                                      : device->installedVersion);
        }
        releaseTag->setText(target);
        retry->setVisible(!releaseError.isEmpty() && !busy);
        const bool canWrite = !busy && device && root != completedRoot && !pending && !removing;
        install->setVisible(device != nullptr);
        install->setEnabled(canWrite && selected.has_value() && change != installer::ReleaseChange::Downgrade);
        remove->setVisible(installed);
        remove->setEnabled(canWrite && installed);
        if (busy)
            return;
        if (!device)
            status->clear();
        else if (root == completedRoot)
            status->setText(completedMessage);
        else if (removing)
            status->setText("Kobalt removal is pending. Eject the Kobo to finish.");
        else if (pending)
            status->setText("An update is pending. Eject the Kobo to apply it.");
        else if (change == installer::ReleaseChange::Downgrade)
            status->setText("This Kobo already has a newer Kobalt version.");
        else
            status->clear();
    }

    void scan()
    {
        if (scanning || busy || removalDevice || selector->view()->isVisible())
            return;
        scanning = true;
        const auto manual = manualRoot;
        auto result = std::make_shared<QList<installer::Device>>();
        auto blocked = std::make_shared<QList<installer::Unsupported>>();
        auto *thread = QThread::create([result, blocked, manual] {
            *result = installer::findDevices(manual, blocked.get());
        });
        connect(thread, &QThread::finished, this, [this, result, blocked, manual] {
            scanning = false;
            if (!busy && !removalDevice && manual == manualRoot && !selector->view()->isVisible())
                showDevices(*result, *blocked);
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }

    void start()
    {
        const int index = selector->currentIndex();
        const auto release = selectedRelease();
        if (!install->isEnabled() || !release || index < 0 || index >= devices.size())
            return;

        runOperation(devices.at(index), release);
    }

    void runOperation(const installer::Device &device, std::optional<installer::Release> release)
    {
        busy = true;
        choose->setEnabled(false);
        updateSelection();
        showInstalling();
        if (!release) {
            activityTitle->setText("Removing Kobalt");
            activityStatus->setText("Queuing removal on your Kobo.");
        }
        auto *thread = QThread::create([this, device, release = std::move(release)] {
            QString message;
            bool success = false;
            try {
                if (release) {
                    installer::downloadAndInstall(device, *release,
                            [this](const QString &step, int percent) {
                        QMetaObject::invokeMethod(this, [this, step, percent] {
                            progress->setRange(0, 100);
                            progress->setValue(percent);
                            activityStatus->setText(step);
                        }, Qt::QueuedConnection);
                    });
                    message = "Kobalt " + release->tag + " is ready. Safely eject the Kobo to apply the update.";
                } else {
                    installer::queueRemoval(device);
                    message = "Removal queued. Safely eject the Kobo to remove Kobalt.";
                }
                success = true;
            } catch (const std::exception &error) {
                message = QString::fromUtf8(error.what());
            }
            QMetaObject::invokeMethod(this, [this, root = device.root, message, success,
                                             removing = !release] {
                busy = false;
                choose->setEnabled(true);
                if (success) {
                    completedRoot = root;
                    completedMessage = message;
                    activityTitle->setText("Ready to eject");
                    progress->setRange(0, 100);
                    progress->setValue(100);
                    activityStatus->setText(removing ? "Safely eject your Kobo to remove Kobalt."
                                                    : "Safely eject your Kobo to apply the update.");
                    doneButton->show();
                } else {
                    pages->setCurrentIndex(0);
                }
                updateSelection();
                status->setText(message);
            }, Qt::QueuedConnection);
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }

    QList<installer::Device> devices;
    QList<installer::Unsupported> unsupported;
    std::optional<installer::Device> removalDevice;
    QString manualRoot;
    QString completedRoot;
    QString completedMessage;
    Releases releases;
    QString releaseError;
    QStackedWidget *pages;
    QLabel *heading;
    QPushButton *exitButton;
    QPushButton *back;
    QPushButton *resume;
    QLabel *firmware;
    QLabel *removalTarget;
    QLabel *activityTitle;
    QLabel *activityStatus;
    QPushButton *doneButton;
    QLabel *releaseTag;
    QLabel *deviceName;
    QLabel *installedLabel;
    QLabel *installedTag;
    QLabel *availableLabel;
    QPushButton *retry;
    QLabel *status;
    QComboBox *selector;
    QPushButton *choose;
    QPushButton *install;
    QPushButton *remove;
    QProgressBar *progress;
    QTimer scanTimer;
    bool scanning = false;
    bool busy = false;
};
}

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
