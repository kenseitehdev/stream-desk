#include "native_twitch.hpp"
#include "appearance.hpp"
#include "companion_geometry.hpp"
#include "opgg_window.hpp"
#include "obs_broadcast.hpp"
#include <QIcon>
#include <QAbstractButton>
#include <QDialog>
#include <QLabel>
#include "tools.hpp"
#include "twitch_player.hpp"
#include "twitch_client_id.hpp"
#include <QApplication>
#include <QCommandLineParser>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QMainWindow>
#include <QScreen>
#include <QStatusBar>
#include <QMessageBox>
#include <QAction>
#include <QMenu>
#include <QMenuBar>
#include <QToolButton>
#include <QTabWidget>
#include <QSizeGrip>
#include <QMouseEvent>
#include <QWindow>
#include <QPlainTextEdit>
#include <QVideoFrame>
#include <QVideoSink>

namespace {
class WindowDrag final : public QObject {
public:
    explicit WindowDrag(QMainWindow &window) : QObject(&window), window(window) {}

    bool eventFilter(QObject *object, QEvent *event) override {
        if (!window.windowFlags().testFlag(Qt::FramelessWindowHint) ||
            window.isFullScreen() || window.isMaximized())
            return QObject::eventFilter(object, event);
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                dragging = !(window.windowHandle() && window.windowHandle()->startSystemMove());
                offset = mouse->globalPosition().toPoint() - window.frameGeometry().topLeft();
                return true;
            }
        }
        if (event->type() == QEvent::MouseMove && dragging) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->buttons().testFlag(Qt::LeftButton)) {
                window.move(mouse->globalPosition().toPoint() - offset);
                return true;
            }
            dragging = false;
        }
        if (event->type() == QEvent::MouseButtonRelease) dragging = false;
        return QObject::eventFilter(object, event);
    }

private:
    QMainWindow &window;
    QPoint offset;
    bool dragging = false;
};
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("NBL");
    app.setApplicationName("TwitchNative"); // Keep the original settings namespace.
    app.setApplicationDisplayName("Stream Desk");
    app.setApplicationVersion(QStringLiteral(TWITCH_NATIVE_VERSION));
    app.setWindowIcon(QIcon(QStringLiteral(":/assets/twitch-native.png")));
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption smoke("smoke", "Construct the Twitch dashboard and check its native widgets.");
    QCommandLineOption playSmoke("playback-probe", "Decode a frame from a public Twitch channel, muted.", "channel");
    QCommandLineOption configureId("configure-client-id", "Save a registered public Client ID for this installation.", "id");
    QCommandLineOption probeQuality("probe-quality", "Use the 720p cap during the playback probe.");
    QCommandLineOption probeQualityLimit("probe-quality-limit", "Select and verify a playback quality cap: 480, 720, 1080, 1440, or 2160.", "height");
    cli.addOption(probeQualityLimit);
    QCommandLineOption probeTransport("probe-transport", "Verify playback buttons and the quality menu during a live playback probe.");
    cli.addOption(probeTransport);
    QCommandLineOption probeVod("probe-vod-seek", "Verify the playback probe can seek in a Twitch VOD.");
    cli.addOption(probeVod);
    cli.addOption(probeQuality);
    cli.addOption(configureId);
    cli.addOption(smoke);
    cli.addOption(playSmoke);
    cli.process(app);
    if (cli.isSet(configureId)) {
        const auto id = cli.value(configureId).trimmed();
        if (!builtInTwitchClientId().isEmpty() || !isTwitchClientId(id)) {
            qWarning("This build has an app ID already, or the supplied public ID is invalid.");
            return 2;
        }
        QSettings settings;
        settings.setValue("twitch/clientId", id);
        settings.sync();
        if (settings.status() != QSettings::NoError) return 3;
        qInfo("Saved public Client ID. Reopen Stream Desk to sign in.");
        return 0;
    }
    const bool testing = cli.isSet(smoke) || cli.isSet(playSmoke);
    QTemporaryDir testSettings;
    if (testing) {
        app.setProperty("disableTwitchSessionPersistence", true);
        if (!testSettings.isValid()) return 2;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, testSettings.path());
        if (cli.isSet(smoke) && builtInTwitchClientId().isEmpty())
            QSettings().setValue("twitch/clientId", QStringLiteral("NotARealOAuthIdTest"));
    }
    QMainWindow window;
    auto *twitch = makeNativeTwitch();
    window.setCentralWidget(twitch);
    window.setWindowTitle(QStringLiteral("Stream Desk %1").arg(app.applicationVersion()));
    window.resize(1280, 800);
    window.setMinimumSize(890, 510);
    applyAppearance(&window, loadAppearance());
    auto *menuBar = window.menuBar();
    const bool platformMenuBar = menuBar->isNativeMenuBar();
    auto *viewMenu = menuBar->addMenu("View");
    auto *appearance = viewMenu->addAction("Appearance…");
    appearance->setMenuRole(QAction::NoRole);
    appearance->setShortcut(QKeySequence::Preferences);
    QObject::connect(appearance, &QAction::triggered, &window, [&] { openAppearance(&window); });
    auto *accountMenu = menuBar->addMenu("Twitch");
    const auto accountAction = [&](const QString &label, const QString &buttonName) {
        auto *action = accountMenu->addAction(label);
        action->setMenuRole(QAction::NoRole);
        QObject::connect(action, &QAction::triggered, &window, [=] {
            if (auto *button = twitch->findChild<QPushButton *>(buttonName)) button->click();
        });
        return action;
    };
    auto *searchTwitch = accountAction("Search Twitch…", "twitchSearch");
    searchTwitch->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    auto *browseTwitch = accountAction("Browse Twitch…", "twitchBrowse");
    browseTwitch->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B));
    accountMenu->addSeparator();
    auto *myProfile = accountAction("My profile…", "twitchMyProfile");
    auto *following = accountAction("Following…", "twitchFollowing");
    auto *followers = accountAction("Followers…", "twitchFollowers");
    auto *notifications = accountAction("Notifications…", "twitchNotifications");
    auto *toolsMenu = menuBar->addMenu("Tools");
    auto *broadcast = toolsMenu->addAction("Broadcast with OBS…");
    broadcast->setMenuRole(QAction::NoRole);
    QObject::connect(broadcast, &QAction::triggered, &window, [&] { showObsBroadcastDialog(&window); });
    toolsMenu->addSeparator();
    auto *opgg = toolsMenu->addAction("Pair with OP.GG Desktop…");
    opgg->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    auto *unpair = toolsMenu->addAction("Exit companion mode");
    auto *permission = toolsMenu->addAction("Allow automatic window arrangement…");
    unpair->setEnabled(false);
#if !defined(Q_OS_MACOS)
    opgg->setEnabled(false);
    permission->setEnabled(false);
#endif
    QObject::connect(permission, &QAction::triggered, &window, [] { requestOpggWindowPermission(); });
    QRect originalTwitch, originalOpgg, movedOpgg;
    QSize originalMinimum;
    bool previousCinema = false;
    bool paired = false;
    auto *cinemaButton = twitch->findChild<QPushButton *>("cinema");
    if (!cinemaButton) return 26;
    auto *dockTimer = new QTimer(&window);
    dockTimer->setInterval(400);
    int attempts = 0;
    const auto fit = [&] {
        const auto bounds = installedOpggBounds();
        if (!bounds.isValid() && ++attempts < 12) return;
        dockTimer->stop();
        if (!bounds.isValid()) {
            window.statusBar()->showMessage("Open an OP.GG Desktop window, then try Pair again.", 9500);
            return;
        }
        auto *screen = QGuiApplication::screenAt(bounds.center());
        if (!screen) screen = window.screen();
        const auto plan = companionGeometry(screen ? screen->availableGeometry() : QRect());
        if (!plan.twitch.isValid()) {
            window.statusBar()->showMessage("This display is too narrow for side-by-side docking.", 9500);
            return;
        }
        if (!paired) {
            originalTwitch = window.geometry();
            originalMinimum = window.minimumSize();
            originalOpgg = bounds;
            previousCinema = cinemaButton->isChecked();
            paired = true;
            unpair->setEnabled(true);
        }
        cinemaButton->setChecked(true);
        window.setMinimumSize(340, 360);
        window.showNormal();
        window.setGeometry(plan.twitch);
        const auto placement = placeInstalledOpgg(plan.opgg);
        if (placement == OpggPlacement::Arranged) {
            movedOpgg = plan.opgg;
            window.statusBar()->showMessage("Twitch and OP.GG are paired.", 7500);
        } else if (placement == OpggPlacement::PermissionNeeded) {
            window.statusBar()->showMessage("Twitch is on the right. Tile OP.GG to the left, or allow window arrangement and pair again.", 15000);
        } else {
            window.statusBar()->showMessage("Twitch is on the right. Move or exit full-screen OP.GG, then try pairing again.", 12000);
        }
    };
    QObject::connect(dockTimer, &QTimer::timeout, &window, fit);
    QObject::connect(opgg, &QAction::triggered, &window, [&] {
        if (!openInstalledOpgg()) {
            window.statusBar()->showMessage("Couldn’t open the installed OP.GG Desktop app.", 9500);
            return;
        }
        attempts = 0;
        dockTimer->start();
    });
    QObject::connect(unpair, &QAction::triggered, &window, [&] {
        dockTimer->stop();
        if (!paired) return;
        if (movedOpgg.isValid()) {
            const auto actual = installedOpggBounds();
            if (qAbs(actual.x() - movedOpgg.x()) <= 8 && qAbs(actual.y() - movedOpgg.y()) <= 8 &&
                qAbs(actual.width() - movedOpgg.width()) <= 8 && qAbs(actual.height() - movedOpgg.height()) <= 8)
                placeInstalledOpgg(originalOpgg);
            movedOpgg = {};
        }
        cinemaButton->setChecked(previousCinema);
        window.setMinimumSize(originalMinimum);
        window.setGeometry(originalTwitch);
        window.statusBar()->clearMessage();
        paired = false;
        unpair->setEnabled(false);
    });
    auto *showMenu = viewMenu->addAction("Show app menu bar");
    showMenu->setMenuRole(QAction::NoRole);
    showMenu->setCheckable(true);
    showMenu->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M));
    auto *showTitleBar = viewMenu->addAction("Show window title bar");
    showTitleBar->setMenuRole(QAction::NoRole);
    showTitleBar->setCheckable(true);
    showTitleBar->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    auto *closeWindow = new QAction(&window);
    closeWindow->setShortcut(QKeySequence::Close);
    auto *minimize = new QAction(&window);
    minimize->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
    QObject::connect(closeWindow, &QAction::triggered, &window, &QWidget::close);
    QObject::connect(minimize, &QAction::triggered, &window, &QWidget::showMinimized);
    window.addActions({showMenu, showTitleBar, appearance, searchTwitch, browseTwitch, opgg, closeWindow, minimize});
    auto *brand = twitch->findChild<QLabel *>("brand");
    auto *grip = twitch->findChild<QSizeGrip *>("windowResizeGrip");
    if (!brand || !grip) return 17;
    brand->installEventFilter(new WindowDrag(window));
    auto *overflow = twitch->findChild<QToolButton *>("menuOverflow");
    if (!overflow) return 14;
    auto *mini = new QMenu(overflow);
    mini->addAction(showMenu);
    mini->addAction(showTitleBar);
    mini->addSeparator();
    mini->addAction(appearance);
    mini->addSeparator();
    mini->addAction(searchTwitch);
    mini->addAction(browseTwitch);
    mini->addSeparator();
    mini->addAction(myProfile);
    mini->addAction(following);
    mini->addAction(followers);
    mini->addAction(notifications);
    mini->addSeparator();
    mini->addAction(broadcast);
    mini->addAction(opgg);
    mini->addAction(unpair);
    mini->addAction(permission);
    overflow->setMenu(mini);
    const auto syncMenu = [=](bool show) {
        viewMenu->menuAction()->setVisible(show);
        accountMenu->menuAction()->setVisible(show);
        toolsMenu->menuAction()->setVisible(show);
        menuBar->setNativeMenuBar(show && platformMenuBar);
        menuBar->setVisible(show);
        overflow->setVisible(!show);
    };
    showMenu->setChecked(QSettings().value("appearance/showMenuBar", true).toBool());
    syncMenu(showMenu->isChecked());
    QObject::connect(showMenu, &QAction::toggled, &window, [=](bool show) {
        syncMenu(show);
        QSettings().setValue("appearance/showMenuBar", show);
    });
    const auto syncTitle = [&](bool show) {
        if (window.windowFlags().testFlag(Qt::FramelessWindowHint) == show) {
            const bool wasVisible = window.isVisible();
            const auto previousState = window.windowState();
            window.setWindowFlag(Qt::FramelessWindowHint, !show);
            if (wasVisible) {
                window.setWindowState(previousState);
                window.show();
            }
        }
        grip->setVisible(!show);
        brand->setToolTip(show ? QString{} : QStringLiteral("Drag here to move the window"));
        brand->setCursor(show ? Qt::ArrowCursor : Qt::OpenHandCursor);
        closeWindow->setEnabled(!show);
        minimize->setEnabled(!show);
    };
    showTitleBar->setChecked(QSettings().value("appearance/showTitleBar", true).toBool());
    syncTitle(showTitleBar->isChecked());
    QObject::connect(showTitleBar, &QAction::toggled, &window, [&](bool show) {
        syncTitle(show);
        QSettings().setValue("appearance/showTitleBar", show);
    });


    if (testing) {
        auto *input = twitch->findChild<QLineEdit *>("watchInput");
        auto *watch = twitch->findChild<QPushButton *>("watchButton");
        auto *favorite = twitch->findChild<QPushButton *>("favoriteButton");
        auto *saved = twitch->findChild<QListWidget *>("favorites");
        auto *recent = twitch->findChild<QListWidget *>("recent");
        auto *discover = twitch->findChild<QPushButton *>("twitchSearch");
        auto *browse = twitch->findChild<QPushButton *>("twitchBrowse");
        auto *chat = twitch->findChild<QWidget *>("chatControls");
        auto *player = static_cast<TwitchPlayer *>(twitch->findChild<QWidget *>("nativePlayer"));
        if (!input || !watch || !favorite || !saved || !recent || !discover || !browse || !chat ||
            !player || discover->isHidden() || browse->isHidden() || !chat->isHidden()) return 3;
        input->setText("https://www.twitch.tv/LoFiGirl");
        favorite->click();
        if (saved->count() != 1 || saved->item(0)->text() != "lofigirl") return 5;
        favorite->click();
        if (saved->count() != 0) return 6;
        if (cli.isSet(smoke)) {
            auto *cinema = twitch->findChild<QPushButton *>("cinema");
            auto *library = twitch->findChild<QWidget *>("libraryPanel");
            auto *chatPanel = twitch->findChild<QWidget *>("chatPanel");
            if (!cinema || !library || !chatPanel) return 8;
            cinema->click();
            if (!library->isHidden() || !chatPanel->isHidden()) return 9;
            cinema->click();
            if (library->isHidden() || chatPanel->isHidden() || !chat->isHidden()) return 10;
            auto *idField = twitch->findChild<QLineEdit *>("clientIdInput");
            if (!idField || !idField->isHidden() || idField->text() != configuredTwitchClientId()) return 11;
            Appearance custom;
            custom.background = parseAppearanceColor("#0E151D");
            custom.text = parseAppearanceColor("EBF7FC");
            custom.accent = parseAppearanceColor("#86cef8");
            custom.opacity = 72;
            saveAppearance(custom);
            const auto saved = loadAppearance();
            applyAppearance(&window, saved);
            if (saved.background != custom.background || saved.text != custom.text ||
                saved.accent != custom.accent || saved.opacity != 72 ||
                qAbs(window.windowOpacity() - 0.72) > 0.01 ||
                !appearanceStyle(saved).contains("background:#86cef8") ||
                parseAppearanceColor("blue").isValid() || parseAppearanceColor("#abc").isValid()) return 12;
            const auto build = championBuild("Xayah");
            const auto profile = summonerProfile("na", "Example Player#NA1");
            if (!build || build->toString() != "https://op.gg/lol/champions/xayah/build" ||
                !profile || profile->toEncoded() != "https://op.gg/lol/summoners/na/Example%20Player-NA1") return 13;
            showMenu->trigger();
            if (showMenu->isChecked() || !menuBar->isHidden() || overflow->isHidden() ||
                !mini->actions().contains(appearance) || !mini->actions().contains(opgg) ||
                !window.actions().contains(showMenu) ||
                QSettings().value("appearance/showMenuBar", true).toBool()) return 15;
            showMenu->trigger();
            // A native Mac menu bar intentionally has no visible widget in the window.
            if (!showMenu->isChecked() || !viewMenu->menuAction()->isVisible() ||
                !accountMenu->menuAction()->isVisible() || !toolsMenu->menuAction()->isVisible() ||
                menuBar->isNativeMenuBar() != platformMenuBar ||
                (!platformMenuBar && menuBar->isHidden()) || !overflow->isHidden() ||
                !QSettings().value("appearance/showMenuBar", false).toBool()) return 16;
            showTitleBar->trigger();
            if (showTitleBar->isChecked() || !window.windowFlags().testFlag(Qt::FramelessWindowHint) ||
                grip->isHidden() || !minimize->isEnabled() || !mini->actions().contains(showTitleBar) ||
                !showMenu->isChecked() || QSettings().value("appearance/showTitleBar", true).toBool())
                return 18;
            showTitleBar->trigger();
            if (!showTitleBar->isChecked() || window.windowFlags().testFlag(Qt::FramelessWindowHint) ||
                !grip->isHidden() || !QSettings().value("appearance/showTitleBar", false).toBool()) return 19;
            const QRect display(-1600, 27, 1600, 950);
            const auto pair = companionGeometry(display);
            if (!display.contains(pair.twitch) || !display.contains(pair.opgg) ||
                pair.twitch.intersects(pair.opgg) || companionGeometry(QRect(0,0,699,500)).twitch.isValid() ||
                !mini->actions().contains(unpair) || !mini->actions().contains(permission)) return 27;
            if (app.windowIcon().pixmap(128, 128).isNull() || !player->hasQualityPreference(">2160p60") ||
                !player->hasQualityPreference(">1440p60") || !mini->actions().contains(broadcast)) return 28;
            for (const auto &name : {"videoSettings", "videoPlayPause", "videoMute", "videoFullscreen", "videoRetry"}) {
                auto *button = player->findChild<QAbstractButton *>(name);
                if (!button || button->icon().isNull() || !button->text().isEmpty() ||
                    button->accessibleName().isEmpty()) return 40;
            }
            auto *accountPanel = twitch->findChild<QWidget *>("accountSetup");
            for (const auto &name : {"twitchMyProfile", "twitchFollowing", "twitchFollowers"})
                if (!twitch->findChild<QAbstractButton *>(name)) return 30;
            auto *bell = twitch->findChild<QAbstractButton *>("twitchNotifications");
            if (!accountPanel || !accountPanel->isHidden() || !mini->actions().contains(notifications) ||
                !bell || bell->icon().isNull() || !bell->text().isEmpty() ||
                bell->accessibleName().isEmpty() || bell->isHidden()) return 31;
            searchTwitch->trigger();
            if (accountPanel->isHidden() || !mini->actions().contains(browseTwitch) ||
                !mini->actions().contains(searchTwitch)) return 32;
            auto *drawer = twitch->findChild<QWidget *>("twitchConnectionsDrawer");
            auto *followingButton = twitch->findChild<QAbstractButton *>("twitchFollowing");
            auto *followersButton = twitch->findChild<QAbstractButton *>("twitchFollowers");
            if (!drawer || !drawer->isHidden() || !followingButton || !followersButton ||
                bell->property("unreadCount").toInt() != 0) return 35;
            followingButton->click();
            if (drawer->isHidden()) return 36;
            auto *followingPane = drawer->findChild<QWidget *>("twitchFollowingPane");
            if (!followingPane || followingPane->isHidden()) return 37;
            followersButton->click();
            auto *followersPane = drawer->findChild<QWidget *>("twitchFollowersPane");
            if (drawer->isHidden() || !followersPane || followersPane->isHidden() ||
                drawer->findChild<QWidget *>("twitchFollowingPane")) return 38;
            followersButton->click();
            if (!drawer->isHidden()) return 39;
            qInfo("Native playback, header bell, follow drawer, and OP.GG layout checks passed.");
            return 0;
        }
        const auto target = parseTarget(cli.value(playSmoke));
        if (!target || (cli.isSet(probeVod) && !target->video) ||
            (cli.isSet(probeTransport) && cli.isSet(probeVod))) return 1;
        int probeCap = 0;
        if (cli.isSet(probeQuality) || cli.isSet(probeQualityLimit)) {
            probeCap = cli.isSet(probeQualityLimit) ? cli.value(probeQualityLimit).toInt() : 720;
            const auto cap = QStringLiteral(">%1p60").arg(probeCap);
            if (!player->hasQualityPreference(cap)) return 28;
            player->setQualityPreference(cap);
        }
        player->mute();
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.show();
        input->setText(target->stored());
        bool gotFrame = false;
        QObject::connect(player->videoSink(), &QVideoSink::videoFrameChanged, &app, [&](const QVideoFrame &frame) {
            if (!frame.isValid() || gotFrame) return;
            gotFrame = true;
            qInfo("Watch click decoded Twitch video: %dx%d", frame.width(), frame.height());
            const bool recentSaved = recent->count() == 1 &&
                recent->item(0)->data(Qt::UserRole).toString() == target->stored();
            const bool qualityOkay = probeCap == 0 || frame.height() <= probeCap;
            if (!recentSaved || !qualityOkay) {
                app.exit(!recentSaved ? 7 : 29);
                return;
            }
            if (cli.isSet(probeTransport)) {
                QTimer::singleShot(0, &app, [&] {
                    auto *pause = player->findChild<QAbstractButton *>("videoPlayPause");
                    auto *full = player->findChild<QAbstractButton *>("videoFullscreen");
                    auto *panel = player->findChild<QWidget *>("playerTransport");
                    auto *gear = player->findChild<QPushButton *>("videoSettings");
                    if (!pause || !full || !panel || !gear || !gear->menu() || !pause->isVisible()) {
                        app.exit(41); return;
                    }
                    const auto before = pause->accessibleName();
                    pause->click();
                    if (pause->accessibleName() == before) { app.exit(42); return; }
                    pause->click();
                    full->click();
                    if (panel->window() == &window) { app.exit(43); return; }
                    full->click();
                    if (panel->window() != &window) { app.exit(44); return; }
                    auto *menu = gear->menu();
                    menu->popup(gear->mapToGlobal(QPoint(0, gear->height())));
                    bool qualityList = false;
                    for (auto *item : menu->actions())
                        if (item->menu() && item->text() == "Available qualities")
                            qualityList = !player->availableQualityLabels().isEmpty() &&
                                          item->menu()->actions().size() >= player->availableQualityLabels().size();
                    menu->close();
                    qInfo("Playback buttons and available qualities: %s", qualityList ? "passed" : "failed");
                    app.exit(qualityList ? 0 : 45);
                });
                return;
            }
            if (!cli.isSet(probeVod)) { app.exit(0); return; }
            auto *engine = player->findChild<QMediaPlayer *>("twitchMediaEngine");
            auto *timeline = player->findChild<QSlider *>("videoTimeline");
            auto *seekProbe = new QTimer(&app);
            QObject::connect(seekProbe, &QTimer::timeout, &app, [&, engine, timeline, seekProbe] {
                if (!engine || !timeline) { app.exit(33); return; }
                if (!timeline->isEnabled() || engine->duration() < 12000) return;
                const auto before = engine->position();
                const auto expected = engine->duration() / 2;
                seekProbe->stop();
                timeline->setSliderDown(true);
                timeline->setSliderPosition(5000);
                timeline->setSliderDown(false);
                QTimer::singleShot(1200, &app, [&, before, expected, engine] {
                    const bool sought = qAbs(engine->position() - expected) < 7000 && engine->position() > before + 4000;
                    qInfo("VOD timeline seek: %s", sought ? "passed" : "failed");
                    app.exit(sought ? 0 : 34);
                });
            });
            seekProbe->start(200);
        });
        QTimer::singleShot(40000, &app, [&] {
            qWarning("No Twitch frame was decoded within 40 seconds.");
            app.exit(4);
        });
        QTimer::singleShot(0, watch, &QPushButton::click);
        return app.exec();
    }
    window.show();
    return app.exec();
}
