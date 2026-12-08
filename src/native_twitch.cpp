#include "native_twitch.hpp"
#include "twitch_discovery.hpp"
#include "target.hpp"
#include "twitch_player.hpp"
#include "twitch_client_id.hpp"
#include "twitch_live_alerts.hpp"
#include "twitch_session.hpp"
#include "twitch_session_store.hpp"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QDialog>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QResizeEvent>
#include <QPixmap>
#include <QStyle>
#include <QSystemTrayIcon>
#include <memory>

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSplitter>
#include <QSizeGrip>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSslSocket>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidget>
#include <functional>
#include <utility>

namespace {
using Result = std::function<void(int, QJsonObject)>;

class NotificationBell final : public QPushButton {
public:
    NotificationBell() {
        setObjectName("twitchNotifications");
        setFixedSize(42, 34);
        setIconSize(QSize(21, 21));
        setCursor(Qt::PointingHandCursor);
        setCount(0);
        updateIcon();
    }

    void setCount(int count) {
        unread = qMax(0, count);
        setProperty("unreadCount", unread);
        const QString label = unread ? QString("Twitch notifications, %1 unread").arg(unread)
                                     : QString("Twitch notifications");
        setAccessibleName(label);
        setToolTip(label);
        update();
    }

protected:
    void changeEvent(QEvent *event) override {
        QPushButton::changeEvent(event);
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
            updateIcon();
    }

    void paintEvent(QPaintEvent *event) override {
        QPushButton::paintEvent(event);
        if (unread == 0) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF badge(width() - 20, 0.5, 19, 15);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#a31e50"));
        painter.drawRoundedRect(badge, 7.5, 7.5);
        auto badgeFont = font();
        badgeFont.setPixelSize(10);
        badgeFont.setBold(true);
        painter.setFont(badgeFont);
        painter.setPen(Qt::white);
        painter.drawText(badge, Qt::AlignCenter, unread > 9 ? QString("9+") : QString::number(unread));
    }

private:
    void updateIcon() {
        QPixmap raster(48, 48);
        raster.setDevicePixelRatio(2);
        raster.fill(Qt::transparent);
        {
            QPainter painter(&raster);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(palette().buttonText().color(), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(Qt::NoBrush);
            QPainterPath bell;
            bell.moveTo(12, 4);
            bell.cubicTo(8.8, 4, 6.5, 6.4, 6.5, 9.9);
            bell.cubicTo(6.5, 13.6, 5.4, 15, 4.1, 16.2);
            bell.quadTo(3.6, 17, 4.6, 17);
            bell.lineTo(19.4, 17);
            bell.quadTo(20.4, 17, 19.9, 16.2);
            bell.cubicTo(18.6, 15, 17.5, 13.6, 17.5, 9.9);
            bell.cubicTo(17.5, 6.4, 15.2, 4, 12, 4);
            bell.closeSubpath();
            bell.moveTo(9.6, 20);
            bell.quadTo(12, 22.6, 14.4, 20);
            painter.drawPath(bell);
        }
        setIcon(QIcon(raster));
    }

    int unread = 0;
};

class TwitchPane final : public QWidget {
public:
    explicit TwitchPane(QWidget *parent) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 14, 16, 12);
        layout->setSpacing(12);
        auto *session = new QHBoxLayout;
        auto *brand = new QLabel("Stream Desk");
        brand->setObjectName("brand");
        session->addWidget(brand);
        intro.setTextFormat(Qt::PlainText);
        intro.setWordWrap(true);
        intro.setObjectName("accountState");
        intro.setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        session->addWidget(&intro, 1);
        session->addStretch();
        session->addWidget(&accountSetup);
        session->addWidget(&notificationsButton);
        auto *overflow = new QToolButton(this);
        overflow->setText("⋯");
        overflow->setAccessibleName("App options");
        overflow->setToolTip("App options");
        overflow->setObjectName("menuOverflow");
        overflow->setPopupMode(QToolButton::InstantPopup);
        overflow->hide();
        session->addWidget(overflow);
        layout->addLayout(session);
        accountBox.setObjectName("accountSetup");
        auto *accountLayout = new QVBoxLayout(&accountBox);
        accountLayout->setContentsMargins(0, 0, 0, 0);
        auto *authRow = new QHBoxLayout;
        clientId.setPlaceholderText("Public Twitch app Client ID");
        clientId.setAccessibleName("Public Twitch app Client ID");
        clientId.setObjectName("clientIdInput");
        clientId.setMaxLength(128);
        authRow->addWidget(&clientId, 1);
        authRow->addWidget(&registerApp);
        authRow->addWidget(&changeClient);
        authRow->addWidget(&signIn);
        authRow->addWidget(&activate);
        authRow->addWidget(&unlink);
        accountLayout->addLayout(authRow);
        auth.setTextFormat(Qt::PlainText);
        auth.setWordWrap(true);
        accountLayout->addWidget(&auth);
        layout->addWidget(&accountBox);
        accountBox.hide();
        updateClientSetup();
        updateCompactHeader(width());
        connect(&changeClient, &QPushButton::clicked, this, [this] {
            if (authenticating || !token.isEmpty() || !builtInTwitchClientId().isEmpty()) return;
            forgetStoredSession();
            settings.remove("twitch/clientId");
            updateClientSetup();
            auth.setText("Enter the public Client ID for your registered Twitch app.");
            clientId.setFocus();
        });
        connect(&accountSetup, &QPushButton::clicked, this, [this] {
            accountBox.setVisible(accountBox.isHidden());
            updateCompactHeader(width());
            if (!accountBox.isHidden() && account.isEmpty()) {
                if (clientId.isHidden()) signIn.setFocus();
                else clientId.setFocus();
            }
        });
        connect(&registerApp, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl("https://dev.twitch.tv/console/apps"));
        });
        activate.hide();
        restoreLink();

        auto *splitter = new QSplitter;
        auto *sidebar = new QWidget;
        sidebar->setObjectName("libraryPanel");
        auto *browse = new QVBoxLayout(sidebar);
        auto *libraryHeading = new QLabel("Library");
        libraryHeading->setObjectName("panelHeading");
        browse->addWidget(libraryHeading);
        myProfileButton.setObjectName("twitchMyProfile");
        followingButton.setObjectName("twitchFollowing");
        followersButton.setObjectName("twitchFollowers");
        browse->addWidget(&myProfileButton);
        auto *socialBottom = new QHBoxLayout;
        socialBottom->addWidget(&followingButton);
        socialBottom->addWidget(&followersButton);
        browse->addLayout(socialBottom);
        librarySidebar = sidebar;
        connectionsDrawer.setObjectName("twitchConnectionsDrawer");
        connectionsDrawer.setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        drawerLayout = new QVBoxLayout(&connectionsDrawer);
        drawerLayout->setContentsMargins(0, 0, 0, 0);
        browse->addWidget(&connectionsDrawer);
        clearConnectionsDrawer();
        connect(&myProfileButton, &QPushButton::clicked, this, [this] { showOwnProfile(); });
        connect(&followingButton, &QPushButton::clicked, this, [this] { showConnections(false); });
        connect(&followersButton, &QPushButton::clicked, this, [this] { showConnections(true); });
        connect(&notificationsButton, &QPushButton::clicked, this, [this] { showLiveNotifications(); });
        livePoll.setInterval(60000);
        connect(&livePoll, &QTimer::timeout, this, [this] { scanLiveAlerts(); });
        connect(&notificationTray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason why) {
            if (why == QSystemTrayIcon::Trigger) showLiveNotifications();
        });
        connect(&notificationTray, &QSystemTrayIcon::messageClicked, this, [this] { showLiveNotifications(); });
        browse->setContentsMargins(0, 0, 8, 0);
        auto *discoverRow = new QHBoxLayout;
        search.setObjectName("twitchSearch");
        browseLive.setObjectName("twitchBrowse");
        search.setToolTip("Find Twitch channels and categories");
        browseLive.setToolTip("Explore live streams and top categories");
        discoverRow->addWidget(&search);
        discoverRow->addWidget(&browseLive);
        browse->addLayout(discoverRow);
        connect(&search, &QPushButton::clicked, this, [this] { showDiscovery(false); });
        connect(&browseLive, &QPushButton::clicked, this, [this] { showDiscovery(true); });
        browse->addWidget(&sample);
        auto *recentHeading = new QLabel("RECENTLY WATCHED");
        recentHeading->setObjectName("eyebrow");
        browse->addWidget(recentHeading);
        recent.setObjectName("recent");
        recent.setAccessibleName("Recently watched Twitch streams");
        browse->addWidget(&recent, 1);
        auto *favoritesHeading = new QLabel("FAVORITES");
        favoritesHeading->setObjectName("eyebrow");
        browse->addWidget(favoritesHeading);
        favorites.setObjectName("favorites");
        favorites.setAccessibleName("Favorite Twitch channels");
        browse->addWidget(&favorites, 1);
        splitter->addWidget(sidebar);
        auto *channelPanel = new QWidget;
        auto *detail = new QVBoxLayout(channelPanel);
        detail->setContentsMargins(4, 0, 4, 0);
        channelPanel->setObjectName("watchPanel");
        splitter->addWidget(channelPanel);
        auto *chatPanel = new QWidget;
        chatPanel->setObjectName("chatPanel");
        auto *chatColumn = new QVBoxLayout(chatPanel);
        chatColumn->setContentsMargins(8, 0, 0, 0);
        auto *chatTitle = new QLabel("Stream chat");
        chatTitle->setObjectName("panelHeading");
        chatColumn->addWidget(chatTitle);
        chatGuest.setTextFormat(Qt::PlainText);
        chatGuest.setWordWrap(true);
        chatGuest.setObjectName("mutedText");
        chatColumn->addWidget(&chatGuest);
        chatColumn->addWidget(&chatSignIn);
        chatColumn->addWidget(&chatBox, 1);
        splitter->addWidget(chatPanel);
        splitter->setChildrenCollapsible(false);
        splitter->setStretchFactor(0, 0);
        splitter->setStretchFactor(1, 1);
        splitter->setStretchFactor(2, 0);
        splitter->setSizes({225, 690, 285});
        layout->addWidget(splitter, 1);
        auto *profileRow = new QHBoxLayout;
        channel.setObjectName("watchInput");
        channel.setPlaceholderText("Channel name or Twitch URL");
        channel.setAccessibleName("Twitch channel name or URL");
        channel.setMaxLength(240);
        profileRow->addWidget(&channel, 1);
        favorite.setObjectName("favoriteButton");
        watch.setObjectName("watchButton");
        profileRow->addWidget(&watch);
        detail->addLayout(profileRow);
        nowPlaying.setTextFormat(Qt::PlainText);
        nowPlaying.setObjectName("nowPlaying");
        detail->addWidget(&nowPlaying);
        auto *watchTools = new QHBoxLayout;
        watchTools->addWidget(&lookup);
        watchTools->addWidget(&favorite);
        watchTools->addWidget(&browser);
        watchTools->addStretch(1);
        watchTools->addWidget(&cinema);
        detail->addLayout(watchTools);
        cinema.setCheckable(true);
        cinema.setObjectName("cinema");
        connect(&cinema, &QPushButton::toggled, this, [sidebar, chatPanel](bool enabled) {
            sidebar->setVisible(!enabled);
            chatPanel->setVisible(!enabled);
        });
        auto *cinemaShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F), this);
        connect(cinemaShortcut, &QShortcut::activated, &cinema, &QPushButton::click);
        connect(&chatSignIn, &QPushButton::clicked, this, [this] {
            if (accountBox.isHidden()) accountSetup.click();
            clientId.setFocus();
        });
        profile.setTextFormat(Qt::PlainText);
        profile.setWordWrap(true);
        profile.setTextInteractionFlags(Qt::TextSelectableByMouse);
        detail->addWidget(&profile);
        player.setObjectName("nativePlayer");
        detail->addWidget(&player, 1);
        auto *chatLayout = new QVBoxLayout(&chatBox);
        chatLayout->setContentsMargins(0, 0, 0, 0);
        chatBox.setObjectName("chatControls");

        auto *chatRow = new QHBoxLayout;
        chatStatus.setTextFormat(Qt::PlainText);
        chatStatus.setWordWrap(true);
        chatStatus.setObjectName("mutedText");
        chatRow->addWidget(&chatStatus, 1);
        chatRow->addWidget(&join);
        chatLayout->addLayout(chatRow);
        transcript.setReadOnly(true);
        transcript.setObjectName("chat");
        transcript.setAccessibleName("Twitch chat transcript");
        transcript.setMaximumBlockCount(500);
        chatLayout->addWidget(&transcript, 1);
        auto *compose = new QHBoxLayout;
        message.setPlaceholderText("Message");
        message.setAccessibleName("Twitch chat message");
        message.setMaxLength(500);
        compose->addWidget(&message, 1);
        compose->addWidget(&send);
        chatLayout->addLayout(compose);
        enableChat(false);
        refreshFavorites();
        refreshRecent();
        player.onFirstFrame = [this](const Target &target) { addRecent(target); };
        setSignedFeatures(false);
        connect(&sample, &QPushButton::clicked, this, [this] {
            channel.setText("lofigirl");
            watchChannel();
        });
        connect(&channel, &QLineEdit::textChanged, this, [this] { updateFavorite(); });
        connect(&favorite, &QPushButton::clicked, this, [this] {
            const auto selected = channelOnly();
            if (!selected) return;
            auto saved = settings.value("twitch/favorites").toStringList();
            if (!saved.removeAll(selected->key)) saved.prepend(selected->key);
            while (saved.size() > 100) saved.removeLast();
            settings.setValue("twitch/favorites", saved);
            refreshFavorites();
        });
        for (auto *list : {&favorites, &recent}) {
            connect(list, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
                channel.setText(item->data(Qt::UserRole).toString());
                watchChannel();
            });
        }

        net.setTransferTimeout(12000);
        irc.setReadBufferSize(65536);
        poll.setSingleShot(true);
        expiry.setSingleShot(true);
        chatTimeout.setSingleShot(true);
        validation.setSingleShot(true);
        renewal.setSingleShot(true);
        connect(&signIn, &QPushButton::clicked, this, [this] {
            if (!token.isEmpty() || !deviceCode.isEmpty() || authenticating) discardAuth("Signed out.");
            else startAuth();
        });
        connect(&unlink, &QPushButton::clicked, this, [this] {
            const bool removed = forgetStoredSession();
            settings.remove("twitch/linked");
            linked.clear();
            unlink.hide();
            clearAuth(removed ? "Twitch account unlinked on this device."
                              : "Unlinked. Automatic sign-in is disabled; the saved Keychain item could not be removed.");
        });
        connect(&activate, &QPushButton::clicked, this, [this] {
            if (!verification.isEmpty()) QDesktopServices::openUrl(verification);
        });
        connect(&poll, &QTimer::timeout, this, [this] { pollDevice(); });
        connect(&expiry, &QTimer::timeout, this, [this] { clearAuth("Twitch device code expired. Start sign-in again."); });
        connect(&renewal, &QTimer::timeout, this, [this] { renewSession(); });
        connect(&validation, &QTimer::timeout, this, [this] { verifyToken(false); });
        connect(&lookup, &QPushButton::clicked, this, [this] { loadProfile(); });
        connect(&channel, &QLineEdit::returnPressed, this, [this] { watchChannel(); });
        connect(&watch, &QPushButton::clicked, this, [this] { watchChannel(); });
        connect(&browser, &QPushButton::clicked, this, [this] {
            if (const auto target = parseTarget(channel.text()))
                QDesktopServices::openUrl(target->url());
            else profile.setText("Enter a Twitch channel name or URL.");
        });
        connect(&join, &QPushButton::clicked, this, [this] { joinChat(); });
        connect(&send, &QPushButton::clicked, this, [this] { sendChat(); });
        connect(&message, &QLineEdit::returnPressed, this, [this] { sendChat(); });
        connect(&irc, &QSslSocket::encrypted, this, [this] {
            irc.write("PASS oauth:" + token + "\r\nNICK " + account.toUtf8() + "\r\n");
        });
        connect(&irc, &QSslSocket::readyRead, this, [this] { readChat(); });
        connect(&irc, &QSslSocket::disconnected, this, [this] {
            chatTimeout.stop();
            enableChat(false);
            if (chatStatus.text().startsWith("Connected") || chatStatus.text().startsWith("Connecting"))
                chatStatus.setText("Chat disconnected. Select Join chat to reconnect.");
        });
        connect(&irc, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            chatTimeout.stop();
            enableChat(false);
            chatStatus.setText("Could not connect to Twitch chat over TLS. Try joining again.");
        });
        auto *resizeGrip = new QSizeGrip(this);
        resizeGrip->setObjectName("windowResizeGrip");
        resizeGrip->setToolTip("Resize window");
        resizeGrip->hide();
        layout->addWidget(resizeGrip, 0, Qt::AlignRight);
        channel.setFocus();
        connect(&chatTimeout, &QTimer::timeout, this, [this] {
            irc.abort();
            chatStatus.setText("Twitch chat connection timed out.");
        });
        QTimer::singleShot(0, this, [this] { restoreSession(); });
    }

    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        updateCompactHeader(event->size().width());
    }

    ~TwitchPane() override {
        irc.disconnect(this);
        irc.abort();
    }

private:
    void updateCompactHeader(int width) {
        const bool compact = width < 520;
        intro.setVisible(!compact);
        cinema.setText(compact ? "Cinema" : "Cinema mode");
        cinema.setAccessibleName("Cinema mode");
        accountSetup.setText(accountBox.isHidden() ? "Account" : "Close");
        accountSetup.setToolTip(accountBox.isHidden() ? "Twitch account" : "Hide Twitch account setup");
        accountSetup.setAccessibleName(accountSetup.toolTip());
    }

    void restoreLink() {
        const auto link = settings.value("twitch/linked").toMap();
        const auto name = link.value("login").toString();
        const auto value = parseTarget(name);
        if (value && !value->video && value->key == name && !link.value("id").toString().isEmpty()) {
            linked = name;
            auth.setText("Linked as " + linked + ". Sign in again for chat and profiles.");
        }
        unlink.setVisible(!linked.isEmpty());
    }

    void finish(QNetworkReply *reply, Result result) {
        connect(reply, &QNetworkReply::finished, this, [this, reply, result = std::move(result)] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto payload = QJsonDocument::fromJson(reply->readAll()).object();
            if (status == 401 && reply->url().host() == "api.twitch.tv" && !account.isEmpty()
                && retryInterval == 0 && !refreshing && !validatingRenewal
                && reply->request().rawHeader("Authorization") == "Bearer " + token)
                renewal.start(0);
            reply->deleteLater();
            result(status, payload);
        });
    }

    void postForm(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &fields, Result result) {
        auto *form = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        for (const auto &[name, value] : fields) {
            QHttpPart part;
            part.setHeader(QNetworkRequest::ContentDispositionHeader,
                           QString("form-data; name=\"%1\"").arg(QString::fromLatin1(name)));
            part.setBody(value);
            form->append(part);
        }
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        auto *reply = net.post(request, form);
        form->setParent(reply);
        finish(reply, std::move(result));
    }

    void get(QNetworkRequest request, Result result) {
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        finish(net.get(request), std::move(result));
    }

    QNetworkRequest helix(const QString &endpoint, const QUrlQuery &query) const {
        QUrl url("https://api.twitch.tv/helix/" + endpoint);
        url.setQuery(query);
        QNetworkRequest request(url);
        request.setRawHeader("Client-Id", registeredId);
        request.setRawHeader("Authorization", "Bearer " + token);
        return request;
    }

    void updateClientSetup() {
        const QString configured = configuredTwitchClientId();
        const bool managed = !builtInTwitchClientId().isEmpty();
        clientId.setText(configured);
        clientId.setVisible(configured.isEmpty());
        registerApp.setVisible(configured.isEmpty());
        changeClient.setVisible(!managed && !configured.isEmpty() && token.isEmpty() && !authenticating);
        if (!configured.isEmpty())
            auth.setText("Twitch sign-in is ready. Approve access in your browser.");
    }

    void startAuth() {
        const auto configured = configuredTwitchClientId();
        const auto id = configured.isEmpty() ? clientId.text().trimmed() : configured;
        if (!isTwitchClientId(id)) {
            auth.setText("Enter a public Twitch app Client ID. No client secret is used.");
            return;
        }
        registeredId = id.toLatin1();
        const int epoch = ++generation;
        authenticating = true;
        changeClient.hide();
        clientId.setEnabled(false);
        signIn.setText("Cancel");
        auth.setText("Requesting a Twitch device code…");
        postForm(QUrl("https://id.twitch.tv/oauth2/device"),
                 {{"client_id", registeredId}, {"scopes", scopes}},
            [this, epoch](int status, const QJsonObject &json) {
                if (epoch != generation) return;
                if (status != 200) {
                    clearAuth("Twitch couldn’t start sign-in. Check the public Client ID and try again.");
                    return;
                }
                deviceCode = json.value("device_code").toString().toUtf8();
                QUrl url(json.value("verification_uri").toString());
                const auto code = json.value("user_code").toString();
                const int seconds = json.value("expires_in").toInt();
                if (deviceCode.isEmpty() || code.isEmpty() || seconds <= 0 || !url.isValid()
                    || url.scheme() != "https" || url.host() != "www.twitch.tv"
                    || url.port() != -1 || !url.userInfo().isEmpty() || url.path() != "/activate") {
                    clearAuth("Twitch returned an invalid device activation response.");
                    return;
                }
                verification = url;
                pollInterval = qBound(1, json.value("interval").toInt(5), 60) * 1000;
                expiry.start(qMin(seconds, 86400) * 1000);
                auth.setText("Twitch device code: " + code + ". Open activation, then approve in your browser.");
                auth.setTextInteractionFlags(Qt::TextSelectableByMouse);
                activate.show();
                poll.start(pollInterval);
            });
    }

    void pollDevice() {
        if (deviceCode.isEmpty()) return;
        const int epoch = generation;
        postForm(QUrl("https://id.twitch.tv/oauth2/token"),
                 {{"client_id", registeredId}, {"scopes", scopes}, {"device_code", deviceCode},
                  {"grant_type", "urn:ietf:params:oauth:grant-type:device_code"}},
            [this, epoch](int status, const QJsonObject &json) {
                if (epoch != generation) return;
                const auto state = json.value("message").toString();
                if (state == "authorization_pending") { poll.start(pollInterval); return; }
                if (state == "slow_down" || status == 429) {
                    pollInterval = qMin(pollInterval + 5000, 90000);
                    poll.start(pollInterval);
                    return;
                }
                if (status == 0 || status >= 500) {
                    poll.start(qMax(pollInterval, 10000));
                    return;
                }
                if (status != 200) {
                    clearAuth("Twitch sign-in was not approved. Start a new sign-in to retry.");
                    return;
                }
                const auto fresh = TwitchSession::parseTokens(json);
                if (!fresh) {
                    clearAuth("Twitch returned an invalid sign-in response.");
                    return;
                }
                expiry.stop();
                deviceCode.clear();
                verification.clear();
                activate.hide();
                auth.setText("Validating Twitch sign-in…");
                acceptTokens(*fresh);
                verifyToken(true);
            });
    }

    void restoreSession() {
        if (authenticating || !token.isEmpty() ||
            !settings.value("twitch/restoreSession", true).toBool()) return;
        if (QCoreApplication::instance()->property("disableTwitchSessionPersistence").toBool()) return;
        const auto id = configuredTwitchClientId();
        const auto user = settings.value("twitch/linked").toMap().value("id").toString();
        if (id.isEmpty() || !TwitchSession::validUserId(user)) return;
        const auto saved = TwitchSession::loadRefresh(id.toLatin1(), user);
        if (saved.status == TwitchSession::StoreStatus::Unavailable) {
#ifdef Q_OS_MACOS
            auth.setText("The saved Twitch sign-in could not be read from Keychain. You can sign in again.");
#endif
            return;
        }
        if (saved.status != TwitchSession::StoreStatus::Ok) return;
        ++generation;
        registeredId = id.toLatin1();
        sessionOwner = user;
        refreshToken = saved.refresh;
        authenticating = true;
        clientId.setEnabled(false);
        changeClient.hide();
        signIn.setText("Cancel");
        auth.setText("Restoring your Twitch sign-in…");
        renewSession();
    }

    void acceptTokens(const TwitchSession::Tokens &fresh) {
        ++credentialRevision;
        token = fresh.access;
        refreshToken = fresh.refresh;
        renewal.start(TwitchSession::refreshDelayMs(fresh.seconds));
    }

    void rememberSession() {
        if (sessionOwner.isEmpty()) return;
        if (QCoreApplication::instance()->property("disableTwitchSessionPersistence").toBool()) return;
        sessionRemembered = TwitchSession::storeRefresh(registeredId, sessionOwner, refreshToken)
                            == TwitchSession::StoreStatus::Ok;
        settings.setValue("twitch/restoreSession", sessionRemembered);
    }

    bool forgetStoredSession() {
        if (QCoreApplication::instance()->property("disableTwitchSessionPersistence").toBool()) return true;
        settings.setValue("twitch/restoreSession", false);
        settings.sync();
        const auto id = registeredId.isEmpty() ? configuredTwitchClientId().toLatin1() : registeredId;
        const auto user = sessionOwner.isEmpty()
            ? settings.value("twitch/linked").toMap().value("id").toString() : sessionOwner;
        if (id.isEmpty() || !TwitchSession::validUserId(user)) return true;
        return TwitchSession::deleteRefresh(id, user) != TwitchSession::StoreStatus::Unavailable;
    }

    void discardAuth(const QString &state) {
        const bool removed = forgetStoredSession();
        clearAuth(removed ? state : state +
            " Automatic sign-in is disabled; the saved Keychain item could not be removed.");
    }

    void renewSession() {
        if (refreshing || refreshToken.isEmpty()) return;
        refreshing = true;
        validation.stop();
        renewal.stop();
        const int epoch = generation;
        const auto encoded = [](const QByteArray &value) {
            return QUrl::toPercentEncoding(QString::fromLatin1(value));
        };
        const auto body = "client_id=" + encoded(registeredId) +
                          "&grant_type=refresh_token&refresh_token=" + encoded(refreshToken);
        QNetworkRequest request(QUrl("https://id.twitch.tv/oauth2/token"));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        finish(net.post(request, body), [this, epoch](int status, const QJsonObject &json) {
            if (epoch != generation) return;
            refreshing = false;
            if (status != 200) {
                if (TwitchSession::refreshFailure(status, json) == TwitchSession::RefreshFailure::Reauthorize) {
                    discardAuth("Twitch no longer authorizes this session. Sign in again.");
                    return;
                }
                retryInterval = TwitchSession::retryDelayMs(retryInterval);
                auth.setText("Twitch could not renew your session yet. Retrying…");
                renewal.start(retryInterval);
                return;
            }
            const auto fresh = TwitchSession::parseTokens(json);
            if (!fresh) {
                discardAuth("Twitch returned an invalid renewal. Sign in again.");
                return;
            }
            retryInterval = 0;
            acceptTokens(*fresh);
            // Device flow refresh tokens are one-use. Save the replacement promptly, tied
            // to the previously verified account; reject an account mismatch on validation.
            rememberSession();
            validatingRenewal = true;
            verifyToken(account.isEmpty());
        });
    }

    void verifyToken(bool initial) {
        if (token.isEmpty() || refreshing) return;
        const int epoch = generation;
        const int revision = credentialRevision;
        QNetworkRequest request(QUrl("https://id.twitch.tv/oauth2/validate"));
        request.setRawHeader("Authorization", "OAuth " + token);
        get(request, [this, epoch, revision, initial](int status, const QJsonObject &json) {
            if (epoch != generation || credentialRevision != revision || refreshing) return;
            if (status == 0 || status == 429 || status >= 500) {
                auth.setText("Twitch couldn’t validate your session yet. Retrying…");
                validation.start(30000);
                return;
            }
            if (status == 401 && !account.isEmpty() && !refreshToken.isEmpty() && !validatingRenewal) {
                renewal.start(0);
                return;
            }
            const auto name = json.value("login").toString();
            const auto userId = json.value("user_id").toString();
            const auto parsed = parseTarget(name);
            const auto grants = json.value("scopes").toArray();
            if (status != 200 || json.value("client_id").toString().toLatin1() != registeredId
                || !parsed || parsed->video || parsed->key != name || !TwitchSession::validUserId(userId)
                || (!sessionOwner.isEmpty() && userId != sessionOwner)
                || !grants.contains(QJsonValue("chat:read")) || !grants.contains(QJsonValue("chat:edit"))) {
                discardAuth("Twitch couldn’t validate your account and chat permissions. Sign in again.");
                return;
            }
            const bool first = account.isEmpty() || initial;
            const auto previousUser = settings.value("twitch/linked").toMap().value("id").toString();
            if (first && sessionOwner.isEmpty()) {
                if (TwitchSession::validUserId(previousUser) && previousUser != userId)
                    TwitchSession::deleteRefresh(registeredId, previousUser);
                sessionOwner = userId;
                rememberSession();
            }
            validatingRenewal = false;
            account = name;
            accountId = userId;
            followingGranted = grants.contains(QJsonValue("user:read:follows"));
            followersGranted = grants.contains(QJsonValue("moderator:read:followers"));
            syncLiveAlerts();
            linked = name;
            settings.setValue("twitch/linked", QVariantMap{{"id", userId}, {"login", linked}});
            unlink.show();
            authenticating = false;
            signIn.setText("Sign out");
            setSignedFeatures(true);
            if (first && drawerKind != DrawerKind::Closed) {
                if (librarySidebar->isHidden()) clearConnectionsDrawer();
                else showConnections(drawerKind == DrawerKind::Followers, false);
            }
            if (first) {
                if (builtInTwitchClientId().isEmpty())
                    settings.setValue("twitch/clientId", QString::fromLatin1(registeredId));
                updateClientSetup();
            }
            auth.setText("Signed in as " + account + (sessionRemembered
                ? ". This device remembers your sign-in."
                : ". Your session renews while the app stays open."));
            validation.start(3600000);
        });
    }

    void clearAuth(const QString &state) {
        ++generation;
        ++lookupSerial;
        poll.stop();
        expiry.stop();
        validation.stop();
        renewal.stop();
        chatTimeout.stop();
        authenticating = refreshing = validatingRenewal = sessionRemembered = false;
        retryInterval = 0;
        token.clear();
        refreshToken.clear();
        sessionOwner.clear();
        registeredId.clear();
        deviceCode.clear();
        verification.clear();
        account.clear();
        accountId.clear();
        followingGranted = followersGranted = false;
        syncLiveAlerts();
        if (socialWindow) socialWindow->close();
        clearConnectionsDrawer();
        alertList.clear();
        alerts.clear();
        unreadAlerts = 0;
        updateAlertText();
        currentRoom.clear();
        irc.abort();
        enableChat(false);
        chatStatus.setText("Chat is not connected.");
        transcript.clear();
        profile.clear();
        setSignedFeatures(false);
        clientId.setEnabled(true);
        activate.hide();
        signIn.setText("Sign in to Twitch");
        updateClientSetup();
        auth.setText(linked.isEmpty() ? state : state + " Linked as " + linked + ".");
    }

    std::optional<Target> channelOnly() const {
        auto target = parseTarget(channel.text());
        if (target && target->video) return {};
        return target;
    }

    void setSignedFeatures(bool enabled) {
        if (!enabled)
            for (const auto &name : {"twitchSearchDialog", "twitchBrowseDialog"})
                for (auto *dialog : findChildren<QDialog *>(QString::fromLatin1(name), Qt::FindDirectChildrenOnly))
                    dialog->close();
        lookup.setVisible(enabled);
        chatBox.setVisible(enabled);
        chatGuest.setVisible(!enabled);
        chatSignIn.setVisible(!enabled);
        intro.setText(enabled ? "Signed in as @" + account : "Guest session");
    }

    void watchChannel() {
        if (const auto target = parseTarget(channel.text())) {
            profile.clear();
            ++lookupSerial;
            nowPlaying.setText(target->video ? target->label() : "@" + target->key);
            if (!currentRoom.isEmpty() && (target->video || currentRoom != target->key.toUtf8())) {
                irc.abort();
                chatTimeout.stop();
                currentRoom.clear();
                transcript.clear();
                enableChat(false);
                chatStatus.setText("Join chat for the new channel.");
            }
            player.play(*target);
            if (!account.isEmpty() && !target->video) loadProfile();
        } else {
            profile.setText("Enter a Twitch channel name or URL.");
        }
    }

    void refreshRecent() {
        recent.clear();
        const auto watched = settings.value("twitch/recent").toStringList();
        for (const auto &value : watched) {
            const auto target = parseTarget(value);
            if (!target) continue;
            auto *item = new QListWidgetItem(target->label(), &recent);
            item->setData(Qt::UserRole, target->stored());
        }
    }

    void addRecent(const Target &target) {
        auto watched = settings.value("twitch/recent").toStringList();
        watched.removeAll(target.stored());
        watched.prepend(target.stored());
        while (watched.size() > 15) watched.removeLast();
        settings.setValue("twitch/recent", watched);
        refreshRecent();
    }

    void updateFavorite() {
        const auto selected = channelOnly();
        favorite.setEnabled(bool(selected));
        const auto saved = settings.value("twitch/favorites").toStringList();
        favorite.setText(selected && saved.contains(selected->key) ? "Unsave" : "Save");
    }

    void refreshFavorites() {
        favorites.clear();
        for (const auto &saved : settings.value("twitch/favorites").toStringList()) {
            const auto target = parseTarget(saved);
            if (!target || target->video || target->key != saved) continue;
            auto *item = new QListWidgetItem(target->key, &favorites);
            item->setData(Qt::UserRole, target->key);
        }
        updateFavorite();
    }

    void showDiscovery(bool browse) {
        if (account.isEmpty()) {
            needAccount();
            if (!authenticating) auth.setText("Sign in to search Twitch channels or browse live streams and categories.");
            return;
        }
        const int epoch = generation;
        openTwitchDiscovery(this, browse,
            [this, epoch](const QString &endpoint, const QUrlQuery &filters, TwitchDiscoveryResult result) {
                if (epoch != generation || account.isEmpty()) { result(401, {}); return; }
                get(helix(endpoint, filters), [this, epoch, result = std::move(result)](int status, QJsonObject json) {
                    if (epoch != generation) result(401, {});
                    else result(status, std::move(json));
                });
            },
            [this, epoch](const QString &login) {
                const auto target = parseTarget(login);
                if (epoch != generation || !target || target->video || target->key != login) return;
                channel.setText(login);
                watchChannel();
            });
    }

    void loadProfile() {
        const auto target = channelOnly();
        if (!target) { profile.setText("Enter a Twitch channel name or channel URL."); return; }
        if (account.isEmpty()) { profile.setText("Sign in to look up native Twitch profiles."); return; }
        const int serial = ++lookupSerial;
        QUrlQuery users;
        users.addQueryItem("login", target->key);
        profile.setText("Looking up " + target->key + "…");
        get(helix("users", users), [this, serial, target](int status, const QJsonObject &json) {
            if (serial != lookupSerial) return;
            if (status != 200) { profile.setText("Twitch profile lookup failed. Try again."); return; }
            const auto list = json.value("data").toArray();
            if (list.isEmpty()) { profile.setText("Twitch channel not found."); return; }
            const auto data = list.at(0).toObject();
            const auto name = data.value("display_name").toString();
            const auto description = data.value("description").toString().left(600);
            const auto summary = name + " (@" + target->key + ")" +
                (description.isEmpty() ? QString() : "\n" + description);
            profile.setText(summary);
            QUrlQuery streams;
            streams.addQueryItem("user_login", target->key);
            get(helix("streams", streams), [this, serial, summary](int state, const QJsonObject &result) {
                if (serial != lookupSerial || state != 200) return;
                const auto items = result.value("data").toArray();
                if (items.isEmpty()) { profile.setText(summary + "\nOffline"); return; }
                const auto stream = items.at(0).toObject();
                profile.setText(summary + "\nLIVE · " + stream.value("title").toString().left(300) +
                    " · " + QString::number(stream.value("viewer_count").toInt()) + " viewers");
            });
        });
    }


    bool needAccount() {
        if (!account.isEmpty()) return false;
        if (accountBox.isHidden()) accountSetup.click();
        if (!authenticating) auth.setText("Sign in to Twitch to use your profile, follows and live notifications.");
        return true;
    }

    QDialog *socialDialog(const QString &title) {
        if (socialWindow) socialWindow->close();
        auto *dialog = new QDialog(this);
        socialWindow = dialog;
        dialog->setWindowTitle(title);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->resize(540, 420);
        return dialog;
    }

    static QLabel *plainLabel(const QString &text, QWidget *parent) {
        auto *label = new QLabel(text, parent);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return label;
    }

    void showOwnProfile() {
        if (needAccount()) return;
        auto *dialog = socialDialog("My Twitch profile");
        auto *layout = new QVBoxLayout(dialog);
        auto *header = new QHBoxLayout;
        auto *avatar = new QLabel(dialog);
        avatar->setFixedSize(80, 80);
        avatar->setAlignment(Qt::AlignCenter);
        auto *identity = plainLabel("@" + account + "\nLoading Twitch profile…", dialog);
        identity->setObjectName("panelHeading");
        header->addWidget(avatar);
        header->addWidget(identity, 1);
        layout->addLayout(header);
        auto *description = plainLabel({}, dialog);
        layout->addWidget(description);
        auto *status = plainLabel("Checking live status…", dialog);
        layout->addWidget(status);
        auto *followingButton = new QPushButton("Following…", dialog);
        auto *followersButton = new QPushButton("Followers…", dialog);
        auto *watchButton = new QPushButton("Watch my channel", dialog);
        auto *buttons = new QHBoxLayout;
        buttons->addWidget(followingButton);
        buttons->addWidget(followersButton);
        buttons->addWidget(watchButton);
        layout->addStretch(1);
        layout->addLayout(buttons);
        connect(followingButton, &QPushButton::clicked, this, [this] { showConnections(false, false); });
        connect(followersButton, &QPushButton::clicked, this, [this] { showConnections(true, false); });
        connect(watchButton, &QPushButton::clicked, dialog, [this, dialog] {
            channel.setText(account);
            watchChannel();
            dialog->close();
        });
        const QPointer<QDialog> alive(dialog);
        const int epoch = generation;
        QUrlQuery id;
        id.addQueryItem("id", accountId);
        get(helix("users", id), [this, alive, epoch, avatar, identity, description](int code, const QJsonObject &data) {
            if (!alive || epoch != generation) return;
            const auto entries = data.value("data").toArray();
            if (code != 200 || entries.isEmpty()) {
                description->setText("Couldn't load the Twitch profile. Reopen this window to retry.");
                identity->setText("@" + account);
                return;
            }
            const auto entry = entries.first().toObject();
            auto display = entry.value("display_name").toString().left(80);
            if (display.isEmpty()) display = account;
            identity->setText(display + "  (@" + account + ")");
            const auto created = QDateTime::fromString(entry.value("created_at").toString(), Qt::ISODate);
            const auto bio = entry.value("description").toString().left(600);
            const auto type = entry.value("broadcaster_type").toString();
            QString details = bio.isEmpty() ? "No bio yet." : bio;
            if (created.isValid()) details += "\n\nJoined " + created.date().toString(Qt::ISODate);
            if (type == "partner") details += "  ·  Twitch Partner";
            if (type == "affiliate") details += "  ·  Twitch Affiliate";
            description->setText(details);
            const QUrl url(entry.value("profile_image_url").toString());
            if (url.scheme() != "https" || url.host() != "static-cdn.jtvnw.net" ||
                url.port() != -1 || !url.userInfo().isEmpty() || url.path().isEmpty()) return;
            QNetworkRequest request(url);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            auto *reply = net.get(request); // Never pass the Helix credentials to the image CDN.
            connect(reply, &QIODevice::readyRead, reply, [reply] {
                if (reply->bytesAvailable() > 1024 * 1024) reply->abort();
            });
            connect(reply, &QNetworkReply::finished, this, [this, reply, alive, epoch, avatar] {
                if (alive && epoch == generation && reply->error() == QNetworkReply::NoError &&
                    reply->bytesAvailable() <= 1024 * 1024) {
                    auto bytes = reply->readAll();
                    QBuffer buffer(&bytes);
                    QImageReader reader(&buffer);
                    const auto size = reader.size();
                    if (size.isValid() && size.width() <= 1024 && size.height() <= 1024) {
                        const auto px = QPixmap::fromImage(reader.read());
                        if (!px.isNull()) avatar->setPixmap(px.scaled(80, 80, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                    }
                }
                reply->deleteLater();
            });
        });
        QUrlQuery live;
        live.addQueryItem("user_id", accountId);
        get(helix("streams", live), [this, alive, epoch, status](int code, const QJsonObject &json) {
            if (!alive || epoch != generation) return;
            if (code != 200) { status->setText("Live status unavailable."); return; }
            const auto data = json.value("data").toArray();
            status->setText(data.isEmpty() ? "Offline" : "LIVE · " + data.first().toObject().value("title").toString().left(200));
        });
        for (const bool mine : {true, false}) {
            QUrlQuery filter;
            filter.addQueryItem(mine ? "broadcaster_id" : "user_id", accountId);
            filter.addQueryItem("first", "1");
            get(helix(mine ? "channels/followers" : "channels/followed", filter),
                [this, alive, epoch, mine, followingButton, followersButton](int code, const QJsonObject &json) {
                    if (!alive || epoch != generation || code != 200 || !json.value("total").isDouble()) return;
                    auto *button = mine ? followersButton : followingButton;
                    button->setText((mine ? QString("Followers (%1)…") : QString("Following (%1)…"))
                        .arg(json.value("total").toInteger()));
                });
        }
        dialog->show();
    }

    enum class DrawerKind { Closed, Following, Followers };

    void describeDrawer() {
        const bool following = drawerKind == DrawerKind::Following;
        const bool followers = drawerKind == DrawerKind::Followers;
        followingButton.setText(following ? "▾ Following" : "▸ Following");
        followersButton.setText(followers ? "▾ Followers" : "▸ Followers");
        followingButton.setAccessibleName(following ? "Following, expanded" : "Following, collapsed");
        followersButton.setAccessibleName(followers ? "Followers, expanded" : "Followers, collapsed");
        followingButton.setToolTip(following ? "Collapse followed channels" : "Show followed channels");
        followersButton.setToolTip(followers ? "Collapse followers" : "Show followers");
    }

    void clearConnectionsDrawer() {
        connectionsDrawer.hide();
        drawerKind = DrawerKind::Closed;
        if (auto *old = drawerLayout->takeAt(0)) {
            auto *widget = old->widget();
            widget->hide();
            widget->setParent(nullptr);
            widget->deleteLater();
            delete old;
        }
        describeDrawer();
    }

    void showConnections(bool followers, bool toggle = true) {
        // Cinema and compact OP.GG pairing intentionally hide the Library.
        // Opening from the app menu in those modes must not disturb the layout.
        if (librarySidebar->isHidden()) {
            if (needAccount()) return;
            auto *dialog = socialDialog(followers ? "My Twitch followers" : "Following on Twitch");
            buildConnectionsPage(dialog, followers, false, [dialog] { dialog->close(); });
            dialog->show();
            return;
        }
        const auto kind = followers ? DrawerKind::Followers : DrawerKind::Following;
        if (toggle && drawerKind == kind) {
            clearConnectionsDrawer();
            return;
        }
        if (socialWindow) socialWindow->close();
        clearConnectionsDrawer();
        drawerKind = kind;
        auto *pane = new QWidget(&connectionsDrawer);
        pane->setObjectName(followers ? "twitchFollowersPane" : "twitchFollowingPane");
        drawerLayout->addWidget(pane);
        if (account.isEmpty()) {
            auto *layout = new QVBoxLayout(pane);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->addWidget(plainLabel(followers ? "Sign in to see your followers."
                                                 : "Sign in to see followed channels.", pane));
            auto *connectAccount = new QPushButton("Connect Twitch", pane);
            connect(connectAccount, &QPushButton::clicked, this, [this] { needAccount(); });
            layout->addWidget(connectAccount);
        } else {
            buildConnectionsPage(pane, followers, true, {});
        }
        describeDrawer();
        connectionsDrawer.show();
    }

    void buildConnectionsPage(QWidget *pane, bool followers, bool compact, std::function<void()> onWatch) {
        auto *layout = new QVBoxLayout(pane);
        if (compact) {
            layout->setContentsMargins(0, 2, 0, 2);
            layout->setSpacing(4);
        }
        auto *status = plainLabel({}, pane);
        auto *rows = new QListWidget(pane);
        rows->setAccessibleName(followers ? "Twitch followers" : "Followed Twitch channels");
        auto *liveOnly = new QCheckBox("Live now", pane);
        if (compact) rows->setFixedHeight(93);
        auto *watchSelected = new QPushButton(compact ? "Watch" : "Watch selected", pane);
        watchSelected->setEnabled(false);
        auto *more = new QPushButton(compact ? "More" : "Load more", pane);
        more->setToolTip("Load the next page");
        more->hide();
        auto *retry = new QPushButton("Refresh", pane);
        auto *controls = new QHBoxLayout;
        controls->addWidget(watchSelected);
        controls->addStretch(1);
        controls->addWidget(retry);
        controls->addWidget(more);
        if (!followers) layout->addWidget(liveOnly);
        layout->addWidget(status);
        layout->addWidget(rows, 1);
        layout->addLayout(controls);
        struct ListState {
            QString cursor;
            QSet<QString> logins;
            int request = 0;
            bool loading = false;
        };
        const auto state = std::make_shared<ListState>();
        const QPointer<QWidget> alive(pane);
        const int epoch = generation;
        auto load = [=](bool reset) {
            if (!alive || epoch != generation || (!reset && (state->loading || state->cursor.isEmpty()))) return;
            if (reset) {
                state->cursor.clear();
                state->logins.clear();
                rows->clear();
            }
            const bool live = !followers && liveOnly->isChecked();
            if (!(followers ? followersGranted : followingGranted)) {
                status->setText(followers
                    ? "Sign out and sign in again to grant access to your channel's follower list."
                    : "Sign out and sign in again to grant access to your followed channels.");
                more->hide();
                return;
            }
            const int serial = ++state->request;
            state->loading = true;
            more->setEnabled(false);
            retry->setEnabled(false);
            status->setText("Loading from Twitch…");
            auto urlQuery = socialQuery(followers ? "broadcaster_id" : "user_id", state->cursor);
            get(helix(followers ? "channels/followers" : live ? "streams/followed" : "channels/followed", urlQuery),
                [=](int code, const QJsonObject &json) {
                    if (!alive || epoch != generation || serial != state->request) return;
                    state->loading = false;
                    retry->setEnabled(true);
                    if (code != 200) {
                        const bool again = !state->cursor.isEmpty();
                        more->setVisible(again);
                        more->setEnabled(again);
                        status->setText(code == 429 ? "Twitch rate limit reached. Try again shortly."
                            : code == 401 ? "Twitch denied access. Check your sign-in permissions."
                            : "Couldn't load Twitch data. Try refreshing.");
                        return;
                    }
                    const auto entries = json.value("data").toArray();
                    for (const auto &value : entries) {
                        const auto entry = value.toObject();
                        const QString login = entry.value(followers || live ? "user_login" : "broadcaster_login").toString();
                        const auto target = parseTarget(login);
                        if (!target || target->video || target->key != login || state->logins.contains(login)) continue;
                        state->logins.insert(login);
                        const auto name = entry.value(followers || live ? "user_name" : "broadcaster_name").toString().left(80);
                        auto *item = new QListWidgetItem((live ? "LIVE · " : "") +
                            (name.isEmpty() || name == login ? "@" + login : name + "  (@" + login + ")"), rows);
                        item->setData(Qt::UserRole, login);
                        const auto title = entry.value("title").toString().left(200);
                        item->setToolTip((item->text() + (live && !title.isEmpty() ? " · " + title : QString{})).toHtmlEscaped());
                    }
                    const auto next = cursorFrom(json);
                    state->cursor = next == state->cursor ? QString{} : next;
                    more->setVisible(!state->cursor.isEmpty());
                    more->setEnabled(!state->cursor.isEmpty());
                    const auto total = json.value("total");
                    const auto noun = followers ? "followers" : live ? "live channels" : "followed channels";
                    if (followers && rows->count() == 0 && total.toInteger() > 0) {
                        status->setText(QString("%1 followers. Twitch didn't grant access to the names.").arg(total.toInteger()));
                    } else if (rows->count() == 0 && state->cursor.isEmpty()) {
                        status->setText(QString("No %1.").arg(noun));
                    } else {
                        status->setText(total.isDouble()
                            ? QString("%1 of %2 %3").arg(rows->count()).arg(total.toInteger()).arg(noun)
                            : QString("%1 %2 loaded").arg(rows->count()).arg(noun));
                    }
                });
        };
        connect(retry, &QPushButton::clicked, pane, [load] { load(true); });
        connect(more, &QPushButton::clicked, pane, [load] { load(false); });
        connect(liveOnly, &QCheckBox::toggled, pane, [load] { load(true); });
        connect(rows, &QListWidget::currentItemChanged, watchSelected,
                [watchSelected](QListWidgetItem *item) { watchSelected->setEnabled(item != nullptr); });
        const auto watchRow = [this, onWatch = std::move(onWatch)](QListWidgetItem *item) {
            if (!item) return;
            channel.setText(item->data(Qt::UserRole).toString());
            watchChannel();
            if (onWatch) onWatch();
        };
        connect(rows, &QListWidget::itemActivated, pane, watchRow);
        connect(watchSelected, &QPushButton::clicked, pane, [=] { watchRow(rows->currentItem()); });
        load(true);
    }

    static QString cursorFrom(const QJsonObject &json) {
        const auto cursor = json.value("pagination").toObject().value("cursor").toString();
        return cursor.size() <= 4096 ? cursor : QString{};
    }

    QUrlQuery socialQuery(const QString &key, const QString &cursor = {}) const {
        QUrlQuery query;
        query.addQueryItem(key, accountId);
        query.addQueryItem("first", "100");
        if (!cursor.isEmpty()) query.addQueryItem("after", QString::fromLatin1(QUrl::toPercentEncoding(cursor)));
        return query;
    }

    void showLiveNotifications() {
        if (needAccount()) return;
        auto *dialog = socialDialog("Twitch notifications");
        auto *layout = new QVBoxLayout(dialog);
        auto *optIn = new QCheckBox("Notify me when a followed channel goes live", dialog);
        optIn->setChecked(settings.value("twitch/liveAlerts", false).toBool());
        optIn->setEnabled(followingGranted);
        layout->addWidget(optIn);
        auto *hint = plainLabel({}, dialog);
        if (!followingGranted)
            hint->setText("Sign out and sign in again to grant access to your followed channels.");
        else if (QSystemTrayIcon::isSystemTrayAvailable() && QSystemTrayIcon::supportsMessages())
            hint->setText("Checks about once a minute while signed in and the app is open. Desktop banners depend on your system's notification settings. Double-click an alert to watch.");
        else
            hint->setText("Checks about once a minute while signed in and the app is open. Desktop banners aren't available here; alerts appear in this list. Double-click to watch.");
        layout->addWidget(hint);
        auto *rows = new QListWidget(dialog);
        rows->setAccessibleName("Twitch live notification history");
        layout->addWidget(rows, 1);
        alertList = rows;
        fillAlertList();
        connect(optIn, &QCheckBox::toggled, this, [this](bool enabled) {
            settings.setValue("twitch/liveAlerts", enabled);
            syncLiveAlerts();
        });
        connect(rows, &QListWidget::itemActivated, dialog, [this, dialog](QListWidgetItem *item) {
            const auto login = item->data(Qt::UserRole).toString();
            if (login.isEmpty()) return;
            channel.setText(login);
            watchChannel();
            dialog->close();
        });
        dialog->show();
        updateAlertText();
    }

    void fillAlertList() {
        if (!alertList) return;
        alertList->clear();
        for (const auto &alert : alerts) {
            auto *row = new QListWidgetItem(alert.label, alertList);
            row->setData(Qt::UserRole, alert.login);
        }
        if (alerts.isEmpty()) {
            auto *empty = new QListWidgetItem("No live alerts in this session.", alertList);
            empty->setFlags(Qt::NoItemFlags);
        }
    }

    void updateAlertText() {
        if (alertList && socialWindow && socialWindow->isVisible() && alertList->window() == socialWindow)
            unreadAlerts = 0;
        notificationsButton.setCount(unreadAlerts);
    }

    void syncLiveAlerts() {
        const bool enabled = !accountId.isEmpty() && followingGranted &&
            settings.value("twitch/liveAlerts", false).toBool();
        if (enabled == livePoll.isActive()) return;
        ++alertsGeneration;
        liveScanBusy = false;
        liveTracker.reset();
        if (!enabled) {
            livePoll.stop();
            notificationTray.hide();
            return;
        }
        if (QSystemTrayIcon::isSystemTrayAvailable() && QSystemTrayIcon::supportsMessages()) {
            notificationTray.setIcon(QApplication::windowIcon().isNull()
                ? style()->standardIcon(QStyle::SP_MediaPlay) : QApplication::windowIcon());
            notificationTray.setToolTip("Stream Desk alerts");
            notificationTray.show();
        }
        livePoll.start();
        scanLiveAlerts();
    }

    void scanLiveAlerts() {
        if (!livePoll.isActive() || liveScanBusy) return;
        liveScanBusy = true;
        const int epoch = alertsGeneration;
        fetchLiveAlertPage(epoch, {}, {}, {}, 0);
    }

    void fetchLiveAlertPage(int epoch, const QString &cursor, QSet<QString> visited,
                            QHash<QString, LiveAlertEntry> snapshot, int page) {
        get(helix("streams/followed", socialQuery("user_id", cursor)),
            [this, epoch, visited = std::move(visited), snapshot = std::move(snapshot), page]
            (int code, const QJsonObject &json) mutable {
                if (epoch != alertsGeneration || !livePoll.isActive()) return;
                if (code != 200 || !json.value("data").isArray()) { liveScanBusy = false; return; }
                const auto entries = json.value("data").toArray();
                for (const auto &value : entries) {
                    const auto data = value.toObject();
                    const auto id = data.value("id").toString();
                    const auto login = data.value("user_login").toString();
                    const auto target = parseTarget(login);
                    if (id.isEmpty() || id.size() > 64 || !target || target->video || target->key != login) continue;
                    const auto display = data.value("user_name").toString().left(80);
                    snapshot.insert(id, {login, display.isEmpty() ? login : display,
                        data.value("title").toString().left(200),
                        QDateTime::fromString(data.value("started_at").toString(), Qt::ISODate)});
                }
                const auto next = cursorFrom(json);
                if (!next.isEmpty()) {
                    if (visited.contains(next) || page >= 21) { liveScanBusy = false; return; }
                    visited.insert(next);
                    fetchLiveAlertPage(epoch, next, std::move(visited), std::move(snapshot), page + 1);
                    return;
                }
                liveScanBusy = false;
                const auto changes = liveTracker.update(snapshot, QDateTime::currentDateTimeUtc());
                if (changes.isEmpty()) return;
                for (const auto &entry : changes) {
                    auto label = QTime::currentTime().toString("HH:mm") + " · " + entry.display + " is live";
                    if (!entry.title.isEmpty()) label += " · " + entry.title;
                    alerts.prepend({entry.login, label});
                }
                while (alerts.size() > 50) alerts.removeLast();
                unreadAlerts = qMin(50, unreadAlerts + int(changes.size()));
                fillAlertList();
                updateAlertText();
                if (notificationTray.isVisible()) {
                    const auto first = changes.first();
                    notificationTray.showMessage(changes.size() == 1 ? first.display + " is live"
                        : QString("%1 followed channels went live").arg(changes.size()),
                        changes.size() == 1 ? first.title : "See Stream Desk’s alerts for details.");
                }
            });
    }

    void enableChat(bool enabled) {
        chatReady = enabled;
        message.setEnabled(enabled);
        send.setEnabled(enabled);
    }

    void joinChat() {
        const auto room = channelOnly();
        if (!room) { chatStatus.setText("Enter a Twitch channel to join chat."); return; }
        if (account.isEmpty()) { chatStatus.setText("Sign in to Twitch to join chat."); return; }
        irc.abort();
        enableChat(false);
        currentRoom = room->key.toUtf8();
        transcript.clear();
        chatStatus.setText("Connecting to #" + room->key + "…");
        irc.connectToHostEncrypted("irc.chat.twitch.tv", 6697);
        chatTimeout.start(15000);
    }

    void sendChat() {
        if (!chatReady || !irc.isEncrypted() || currentRoom.isEmpty()) return;
        const QString input = message.text();
        const auto value = input.toUtf8();
        if (input.trimmed().isEmpty() || value.contains('\r') || value.contains('\n') || value.contains('\0')
            || value.size() + currentRoom.size() + 13 > 512) {
            chatStatus.setText("Use a single nonempty chat line under the IRC byte limit.");
            return;
        }
        if (irc.write("PRIVMSG #" + currentRoom + " :" + value + "\r\n") < 0) {
            chatStatus.setText("Couldn’t send message. Rejoin chat and try again.");
            return;
        }
        transcript.appendPlainText(account + ": " + input);
        message.clear();
    }

    void readChat() {
        while (irc.canReadLine()) {
            QByteArray line = irc.readLine(8193);
            if (line.size() > 8192) { irc.abort(); return; }
            if (line.endsWith("\n")) line.chop(1);
            if (line.endsWith("\r")) line.chop(1);
            if (line.startsWith("PING ")) {
                irc.write("PONG " + line.mid(5) + "\r\n");
                continue;
            }
            if (line.contains(" 001 ")) {
                irc.write("JOIN #" + currentRoom + "\r\n");
                continue;
            }
            const QByteArray room = "#" + currentRoom;
            if (line.contains(" 366 ") && line.contains(" " + room + " ")) {
                chatTimeout.stop();
                enableChat(true);
                chatStatus.setText("Connected to " + QString::fromLatin1(room));
                continue;
            }
            if (line.contains(" NOTICE ") && line.contains(" :")) {
                transcript.appendPlainText("Twitch: " + QString::fromUtf8(line.mid(line.indexOf(" :") + 2)));
                continue;
            }
            const auto marker = QByteArray(" PRIVMSG ") + room + " :";
            const auto start = line.indexOf(marker);
            if (line.startsWith(':') && start > 0) {
                const auto separator = line.indexOf('!');
                const auto username = QString::fromUtf8(line.mid(1, separator > 0 ? separator - 1 : start - 1));
                transcript.appendPlainText(username + ": " + QString::fromUtf8(line.mid(start + marker.size())));
            }
        }
        if (irc.bytesAvailable() > 8192) {
            irc.abort();
            chatStatus.setText("Twitch closed chat after a malformed response.");
        }
    }

    QSettings settings;
    QNetworkAccessManager net;
    QSslSocket irc;
    struct Alert { QString login, label; };
    QList<Alert> alerts;
    LiveAlertTracker liveTracker;
    QSystemTrayIcon notificationTray;
    QPointer<QDialog> socialWindow;
    QPointer<QListWidget> alertList;
    QTimer poll, expiry, validation, renewal, chatTimeout, livePoll;
    QWidget *librarySidebar = nullptr;
    QVBoxLayout *drawerLayout = nullptr;
    DrawerKind drawerKind = DrawerKind::Closed;
    // Containers that own other member widgets must outlive them.
    QWidget accountBox, chatBox, connectionsDrawer;
    QLineEdit clientId, channel, message;
    QListWidget favorites, recent;
    QPushButton accountSetup{"Account"}, registerApp{"Developer portal"}, changeClient{"Change app ID"}, sample{"Try Lofi Girl"};
    QLabel intro, nowPlaying{"Watch"}, chatGuest{"Sign in to follow the conversation. Watching doesn’t require an account."};
    QPushButton cinema{"Cinema mode"}, chatSignIn{"Connect Twitch account"};
    QPushButton myProfileButton{"My profile"}, followingButton{"Following"}, followersButton{"Followers"};
    NotificationBell notificationsButton;
    QPushButton search{"Search…"}, browseLive{"Browse…"}, favorite{"Save"};
    QPushButton signIn{"Sign in to Twitch"}, activate{"Open activation"}, unlink{"Unlink"}, lookup{"Profile"},
                watch{"Watch"}, browser{"Browser"}, join{"Join chat"}, send{"Send"};
    QLabel auth{"Register a public Twitch app to use profiles and chat. No client secret needed."},
           profile{}, chatStatus{"Chat is not connected."};
    QPlainTextEdit transcript;
    TwitchPlayer player;
    QUrl verification;
    const QByteArray scopes{"chat:read chat:edit user:read:follows moderator:read:followers"};
    QByteArray registeredId, deviceCode, token, refreshToken, currentRoom;
    QString account, accountId, linked, sessionOwner;
    int alertsGeneration = 0, unreadAlerts = 0;
    bool followingGranted = false, followersGranted = false, liveScanBusy = false;
    int generation = 0, lookupSerial = 0, pollInterval = 5000;
    int retryInterval = 0, credentialRevision = 0;
    bool refreshing = false, validatingRenewal = false, sessionRemembered = false;
    bool authenticating = false, chatReady = false;
};
} // namespace

QWidget *makeNativeTwitch(QWidget *parent) {
    return new TwitchPane(parent);
}
