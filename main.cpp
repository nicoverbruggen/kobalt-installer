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
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QPainter>
#include <QPalette>
#include <QStyleHints>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>

namespace {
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
            "QLabel#detail[alert=\"true\"] { color: %4; }"
            // The border shows the focus. Without "outline: none", Fusion also paints a grey
            // block behind the text of a button that got its focus from the keyboard.
            "QPushButton { background: %3; color: %4; padding: 0 16px; border: 1px solid %5; border-radius: 6px; outline: none; }"
            "QPushButton:hover, QPushButton:focus { border: 2px solid %4; }"
            "QPushButton#quiet { border: 1px solid transparent; padding: 0; font-size: 13px; color: %4; text-decoration: underline; }"
            "QPushButton#quiet:focus, QPushButton#quiet:hover { border-color: %5; }"
            "QPushButton[primary=\"true\"] { background: %4; color: %3; border: 1px solid %4; padding: 0 15px; border-radius: 5px; }"
            "QPushButton[primary=\"true\"]:hover, QPushButton[primary=\"true\"]:focus { border: 2px solid %5; }"
            "QPushButton[primary=\"true\"]:disabled { background: %6; color: %2; border-color: %6; }"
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

// The style sheet selects on these properties, so a change needs a new polish.
void setStyleProperty(QWidget *widget, const char *name, bool value)
{
    if (widget->property(name).toBool() == value)
        return;
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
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
        setStyleProperty(install, "primary", true);
        setup->addAction(install);

        auto *activity = new WizardPage;
        activityTitle = activity->title;
        auto *activityLayout = activity->body;
        progress = new QProgressBar;
        progress->setAccessibleName("Progress");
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
        const auto leaveActivity = [this] {
            showPage(setupPage);
            updateSelection();
        };
        activityBack = new QPushButton("< Back");
        activity->addAction(activityBack, true);
        connect(activityBack, &QPushButton::clicked, this, leaveActivity);
        doneButton = new QPushButton("Done");
        activity->addAction(doneButton);
        connect(doneButton, &QPushButton::clicked, this, leaveActivity);
        tryAgain = new QPushButton("Try again");
        setStyleProperty(tryAgain, "primary", true);
        activity->addAction(tryAgain);
        connect(tryAgain, &QPushButton::clicked, this, [this] {
            if (!busy && lastOperation) {
                const auto operation = *lastOperation;
                runOperation(operation.device, operation.release);
            }
        });
        finishedExit = new QPushButton("Exit");
        setStyleProperty(finishedExit, "primary", true);
        activity->addAction(finishedExit);
        connect(finishedExit, &QPushButton::clicked, this, &QWidget::close);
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
        cancel = new QPushButton("< Back");
        removal->addAction(cancel, true);
        auto *confirm = new QPushButton("Remove Kobalt");
        setStyleProperty(confirm, "primary", true);
        removal->addAction(confirm);
        pages->addWidget(removal);
        connect(remove, &QPushButton::clicked, this, [this] { showRemoval(); });
        connect(cancel, &QPushButton::clicked, this, [this] {
            removalDevice.reset();
            showPage(setupPage);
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
        setTabOrder({selector, retry, exitButton, back, choose, resume, remove, install});

        connect(selector, &QComboBox::currentIndexChanged, this, [this] { updateSelection(); });
        connect(choose, &QPushButton::clicked, this, [this] {
            const auto folder = QFileDialog::getExistingDirectory(this, "Select the Kobo drive",
                                                                  selector->currentData().toString());
            if (!folder.isEmpty())
                select(folder);
        });
        connect(install, &QPushButton::clicked, this, [this] { start(); });
        connect(retry, &QPushButton::clicked, this, [this] { checkReleases(); });
        if (!testReleases.isEmpty()) {
            try {
                releases = installer::readReleases(testReleases);
            } catch (const std::exception &failure) {
                releaseError = QString::fromUtf8(failure.what());
            }
            releasesChecked = true;
        }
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
        heading->setText("KOBO INSTALLER");
        setActivity(Activity::Running);
        showPage(activityPage);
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
        showPage(removalPage);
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

    void keyPressEvent(QKeyEvent *event) override
    {
        // This window is not a dialog, so Qt has no default button to press.
        QPushButton *button = nullptr;
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            button = qobject_cast<QPushButton *>(focusWidget());
            if (!button)
                button = primaryAction();
        } else if (event->key() == Qt::Key_Escape) {
            button = backAction();
        }
        if (button && button->isVisible() && button->isEnabled())
            button->click();
        else
            QWidget::keyPressEvent(event);
    }

private:
    enum Page { setupPage, activityPage, removalPage };
    enum class Activity { Running, AwaitingEject, Finished, Failed };

    struct Operation
    {
        installer::Device device;
        std::optional<installer::Release> release;
    };

    struct Notice
    {
        QString text;
        bool alert = false;
        bool retry = false;
    };

    QPushButton *primaryAction() const
    {
        switch (pages->currentIndex()) {
        case setupPage:
            if (install->isHidden())
                return resume;
            // A reinstall is offered, but Enter does not start one on an up-to-date Kobo.
            return install->property("primary").toBool() ? install : nullptr;
        case activityPage:
            return activityState == Activity::AwaitingEject ? doneButton
                    : activityState == Activity::Finished ? finishedExit
                    : activityState == Activity::Failed ? tryAgain : nullptr;
        default:
            // Removal changes the Kobo, so Enter does not confirm it.
            return nullptr;
        }
    }

    QPushButton *backAction() const
    {
        switch (pages->currentIndex()) {
        case setupPage:
            return back;
        case activityPage:
            return activityState == Activity::AwaitingEject ? doneButton : activityBack;
        default:
            return cancel;
        }
    }

    void showPage(Page page)
    {
        pages->setCurrentIndex(page);
        focusAction();
    }

    // Keeps the keyboard focus on the main action, so that the first key press after a
    // change does not land on Exit or Back.
    void focusAction()
    {
        auto *button = primaryAction();
        if (!button && pages->currentIndex() == removalPage)
            button = cancel;
        if (button && !button->isHidden() && button->isEnabled())
            button->setFocus();
        else
            setFocus();
    }

    void setActivity(Activity state)
    {
        activityState = state;
        progress->setVisible(state != Activity::Failed);
        setStyleProperty(activityStatus, "alert", state == Activity::Failed);
        activityBack->setVisible(state == Activity::Finished || state == Activity::Failed);
        doneButton->setVisible(state == Activity::AwaitingEject);
        tryAgain->setVisible(state == Activity::Failed);
        finishedExit->setVisible(state == Activity::Finished);
        focusAction();
    }

    void showFinished()
    {
        activityTitle->setText("Finishing on your Kobo");
        const bool removed = lastOperation && !lastOperation->release;
        activityStatus->setText(removed
                ? "Your Kobo is removing Kobalt and restarts when it is done. You can close this window."
                : "Your Kobo is installing Kobalt and restarts when it is done. You can close this window.");
        setActivity(Activity::Finished);
    }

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
        selectError.clear();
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
            selectError = QString::fromUtf8(error.what());
            updateSelection();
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
        if (!completedRoot.isEmpty() && selector->findData(completedRoot) < 0) {
            // The drive is gone, so the user ejected the Kobo.
            if (pages->currentIndex() == activityPage && activityState == Activity::AwaitingEject)
                showFinished();
            completedRoot.clear();
        }
        updateSelection();
    }

    std::optional<installer::Release> selectedRelease() const
    {
        const auto index = selector->currentIndex();
        if (index < 0 || index >= devices.size())
            return std::nullopt;
        return devices.at(index).qtMajor == 5 ? releases.qt5.release : releases.qt6.release;
    }

    void checkReleases()
    {
        releasesChecked = false;
        releases = {};
        releaseError.clear();
        updateSelection();
        auto result = std::make_shared<installer::Releases>();
        auto error = std::make_shared<QString>();
        auto *thread = QThread::create([result, error] {
            try {
                *result = installer::readReleases(installer::fetchReleases());
                if (!result->qt5.release && !result->qt6.release && result->qt5.error.isEmpty() && result->qt6.error.isEmpty())
                    *error = "No Kobo release is available.";
            } catch (const std::exception &failure) {
                *error = QString::fromUtf8(failure.what());
            }
        });
        connect(thread, &QThread::finished, this, [this, result, error] {
            releasesChecked = true;
            releases = *result;
            releaseError = *error;
            updateSelection();
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }

    QString releaseIssue(const installer::Device *device) const
    {
        if (!releaseError.isEmpty())
            return releaseError;
        if (device)
            return device->qtMajor == 5 ? releases.qt5.error : releases.qt6.error;
        if (!releases.qt5.release && !releases.qt6.release)
            return releases.qt5.error.isEmpty() ? releases.qt6.error : releases.qt5.error;
        return {};
    }

    Notice notice(const installer::Device *device, installer::ReleaseChange change,
                  bool hasRelease) const
    {
        if (!device) {
            if (!selectError.isEmpty())
                return {selectError, true};
            if (!releaseIssue(device).isEmpty())
                return {releaseIssue(device), true, true};
            if (devices.isEmpty() && unsupported.isEmpty())
                return {"Looking for your Kobo…"};
            return {};
        }
        if (device->root == completedRoot)
            return {completedMessage};
        if (device->kobalt == installer::KobaltState::RemovalPending)
            return {"Kobalt removal is pending. Eject the Kobo to finish."};
        if (device->pendingUpdate)
            return {"An update is pending. Eject the Kobo to apply it."};
        if (!releaseIssue(device).isEmpty())
            return {releaseIssue(device), true, true};
        if (!hasRelease && releasesChecked)
            return {"No Kobalt release is available for this firmware."};
        if (change == installer::ReleaseChange::Downgrade)
            return {"This Kobo already has a newer Kobalt version."};
        if (change == installer::ReleaseChange::Reinstall)
            return {"Kobalt is up to date."};
        return {};
    }

    void updateSelection()
    {
        // Read this first: Qt moves the focus to the next control when it hides the focused one.
        const auto *focused = focusWidget();
        const auto root = selector->currentData().toString();
        selector->setEnabled(!busy && devices.size() > 1);
        const auto index = selector->currentIndex();
        const auto *device = root.isEmpty() ? nullptr : &devices.at(index);
        const bool installed = device && device->kobalt == installer::KobaltState::Installed;
        const bool removing = device && device->kobalt == installer::KobaltState::RemovalPending;
        const bool pending = device && device->pendingUpdate;
        if (device)
            selectError.clear();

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
        // Nothing needs to be done on an up-to-date Kobo, so a reinstall is not the main action.
        setStyleProperty(install, "primary", change != installer::ReleaseChange::Reinstall);

        auto latest = selected;
        if (!device) {
            latest = releases.qt5.release;
            if (releases.qt6.release && (!latest || releases.qt6.release->published > latest->published))
                latest = releases.qt6.release;
        }
        QString target;
        if (latest)
            target = latest->tag;
        else if (!releaseIssue(device).isEmpty())
            target = "Could not check";
        else if (releasesChecked)
            target = "None for this firmware";
        else
            target = "Checking…";

        const bool welcome = device == nullptr;
        const auto *blocked = welcome && devices.isEmpty() && !unsupported.isEmpty()
                ? &unsupported.first() : nullptr;
        heading->setText(welcome && pages->currentIndex() == setupPage ? "WELCOME TO KOBALT" : "KOBO INSTALLER");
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
        const bool canWrite = !busy && device && root != completedRoot && !pending && !removing;
        install->setVisible(device && change != installer::ReleaseChange::Downgrade);
        install->setEnabled(canWrite && selected.has_value());
        remove->setVisible(installed);
        remove->setEnabled(canWrite && installed);

        const auto message = notice(device, change, selected.has_value());
        status->setText(message.text);
        setStyleProperty(status, "alert", message.alert);
        retry->setVisible(message.retry && !busy);

        // Move the focus only when no control had it or the focused control went away, so
        // that a refresh does not undo the user's own Tab presses.
        if (!focused || focused == this || focused->isHidden() || !focused->isEnabled())
            focusAction();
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
        lastOperation = Operation{device, release};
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
                    activityStatus->setText(removing
                            ? "Safely eject your Kobo and unplug it. It then removes Kobalt and restarts."
                            : "Safely eject your Kobo and unplug it. It then installs Kobalt and restarts.");
                    setActivity(Activity::AwaitingEject);
                } else {
                    // The reason stays on this page, where the user was looking when it failed.
                    activityTitle->setText(removing ? "Removal failed" : "Installation failed");
                    activityStatus->setText(message);
                    setActivity(Activity::Failed);
                }
                updateSelection();
            }, Qt::QueuedConnection);
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }

    QList<installer::Device> devices;
    QList<installer::Unsupported> unsupported;
    std::optional<installer::Device> removalDevice;
    std::optional<Operation> lastOperation;
    Activity activityState = Activity::Running;
    QString selectError;
    QString manualRoot;
    QString completedRoot;
    QString completedMessage;
    installer::Releases releases;
    QString releaseError;
    bool releasesChecked = false;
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
    QPushButton *activityBack;
    QPushButton *tryAgain;
    QPushButton *finishedExit;
    QPushButton *cancel;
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
