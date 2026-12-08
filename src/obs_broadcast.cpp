#include "obs_broadcast.hpp"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkProxy>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QWebSocket>

namespace {
class BroadcastDialog final : public QDialog {
public:
    explicit BroadcastDialog(QWidget *parent) : QDialog(parent) {
        setWindowTitle(tr("Broadcast with OBS"));
        setMinimumWidth(450);
        auto *layout = new QVBoxLayout(this);
        auto *instructions = new QLabel(tr("In OBS Studio, configure Twitch in Settings → Stream. "
            "Then enable the WebSocket server and its authentication in Tools → WebSocket Server Settings. "
            "This app controls OBS; OBS captures and encodes your scenes."), this);
        instructions->setWordWrap(true);
        layout->addWidget(instructions);

        auto *fields = new QFormLayout;
        m_port = new QSpinBox(this);
        m_port->setRange(1, 65535);
        m_port->setValue(4455);
        m_port->setObjectName("obsPort");
        fields->addRow(tr("Local OBS port"), m_port);
        m_password = new QLineEdit(this);
        m_password->setEchoMode(QLineEdit::Password);
        m_password->setMaxLength(1024);
        m_password->setPlaceholderText(tr("Not your Twitch stream key"));
        m_password->setObjectName("obsPassword");
        fields->addRow(tr("OBS WebSocket password"), m_password);
        layout->addLayout(fields);
        m_status = new QLabel(this);
        m_status->setObjectName("obsStatus");
        m_status->setWordWrap(true);
        layout->addWidget(m_status);
        auto *controls = new QHBoxLayout;
        m_connect = new QPushButton(tr("Connect"), this);
        m_connect->setObjectName("obsConnect");
        m_start = new QPushButton(tr("Go live"), this);
        m_start->setObjectName("obsStart");
        m_end = new QPushButton(tr("End stream"), this);
        m_end->setObjectName("obsEnd");
        auto *close = new QPushButton(tr("Close"), this);
        for (auto *button : {m_connect, m_start, m_end, close}) {
            button->setAutoDefault(false);
            controls->addWidget(button);
        }
        layout->addLayout(controls);
        auto *closing = new QLabel(tr("Closing this window or disconnecting does not stop OBS."), this);
        closing->setWordWrap(true);
        layout->addWidget(closing);

        m_socket.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
        m_socket.setMaxAllowedIncomingMessageSize(1024 * 1024);
        m_deadline.setSingleShot(true);
        m_refresh.setInterval(2000);
        connect(&m_deadline, &QTimer::timeout, this, [this] {
            disconnectWith(tr("OBS did not respond. Check OBS for the current stream state."));
        });
        connect(&m_refresh, &QTimer::timeout, this, [this] {
            if (m_phase == Phase::Ready && m_pending.isEmpty()) request("GetStreamStatus");
        });
        connect(&m_socket, &QWebSocket::textMessageReceived, this,
                [this](const QString &message) { receive(message); });
        connect(&m_socket, &QWebSocket::disconnected, this, [this] {
            if (m_phase == Phase::Idle) return;
            const auto code = static_cast<int>(m_socket.closeCode());
            disconnectWith(code == 4009 ? tr("OBS rejected the WebSocket password.") :
                tr("OBS disconnected. Check OBS for the current stream state."));
        });
        connect(&m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            if (m_phase != Phase::Idle)
                disconnectWith(tr("Could not connect to local OBS. Check that OBS is running and its WebSocket server is enabled."));
        });
        connect(m_connect, &QPushButton::clicked, this, [this] {
            if (m_phase != Phase::Idle) {
                disconnectWith(tr("Disconnected. This does not stop OBS."));
                return;
            }
            if (m_password->text().isEmpty()) {
                m_status->setText(tr("Enter the password from OBS WebSocket Server Settings."));
                return;
            }
            // Only a numeric loopback address is supported. No proxy, host field, or auto-reconnect.
            m_phase = Phase::Hello;
            m_status->setText(tr("Connecting to local OBS…"));
            updateButtons();
            m_deadline.start(6000);
            QUrl endpoint(QStringLiteral("ws://127.0.0.1"));
            endpoint.setPort(m_port->value());
            m_socket.open(endpoint);
        });
        connect(m_start, &QPushButton::clicked, this, [this] {
            if (!m_start->isEnabled()) return;
            const auto answer = QMessageBox::question(this, tr("Start OBS broadcast?"),
                tr("This starts a live broadcast with OBS’s current scene and streaming destination. "
                   "Check that OBS is set to Twitch and the correct account. Go live now?"),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer == QMessageBox::Yes && m_start->isEnabled()) request("StartStream");
        });
        connect(m_end, &QPushButton::clicked, this, [this] {
            if (m_end->isEnabled()) request("StopStream");
        });
        connect(close, &QPushButton::clicked, this, &QDialog::close);
        m_status->setText(tr("Not connected to OBS."));
        updateButtons();
    }

    ~BroadcastDialog() override {
        m_socket.disconnect(this);
        m_socket.abort();
    }

private:
    enum class Phase { Idle, Hello, Identifying, Ready };
    void updateButtons() {
        const bool idle = m_phase == Phase::Idle;
        const bool ready = m_phase == Phase::Ready && m_haveStatus;
        m_port->setEnabled(idle);
        m_connect->setText(idle ? tr("Connect") : tr("Disconnect"));
        m_password->setEnabled(idle);
        m_start->setEnabled(ready && !m_active && !m_changing);
        m_end->setEnabled(ready && m_active && !m_changing);
    }

    void disconnectWith(const QString &message) {
        m_phase = Phase::Idle;
        m_haveStatus = false;
        m_pending.clear();
        m_requestType.clear();
        m_commandError.clear();
        m_changing = false;
        m_deadline.stop();
        m_refresh.stop();
        m_password->clear();
        m_socket.abort();
        m_status->setText(message);
        updateButtons();
    }

    void send(int op, const QJsonObject &data) {
        m_socket.sendTextMessage(QString::fromUtf8(
            QJsonDocument(QJsonObject{{"op", op}, {"d", data}}).toJson(QJsonDocument::Compact)));
    }

    void request(const QString &type) {
        if (m_phase != Phase::Ready) return;
        if (type != "GetStreamStatus") {
            m_changing = true;
            m_expectActive = (type == "StartStream");
            m_changeClock.start();
            m_commandError.clear();
            m_status->setText(type == "StartStream" ? tr("Starting OBS broadcast…") : tr("Ending OBS broadcast…"));
        }
        m_pending = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_requestType = type;
        updateButtons();
        m_deadline.start(6000);
        send(6, {{"requestType", type}, {"requestId", m_pending}});
    }

    void receive(const QString &message) {
        const auto object = QJsonDocument::fromJson(message.toUtf8()).object();
        const auto op = object.value("op").toInt(-1);
        const auto data = object.value("d").toObject();

        if (m_phase == Phase::Hello && op == 0) {
            const auto auth = data.value("authentication").toObject();
            const auto salt = auth.value("salt").toString().toUtf8();
            const auto challenge = auth.value("challenge").toString().toUtf8();
            if (data.value("rpcVersion").toInt() < 1 || salt.isEmpty() || challenge.isEmpty()) {
                disconnectWith(tr("An authenticated OBS WebSocket v5 server is required."));
                return;
            }
            auto password = m_password->text().toUtf8();
            password.append(salt);
            auto secret = QCryptographicHash::hash(password, QCryptographicHash::Sha256).toBase64();
            password.fill('\0');
            m_password->clear();
            secret.append(challenge);
            const auto response = QCryptographicHash::hash(secret, QCryptographicHash::Sha256).toBase64();
            secret.fill('\0');
            m_phase = Phase::Identifying;
            send(1, {{"rpcVersion", 1}, {"authentication", QString::fromLatin1(response)}, {"eventSubscriptions", 0}});
            return;
        }

        if (m_phase == Phase::Identifying && op == 2) {
            if (data.value("negotiatedRpcVersion").toInt() != 1) {
                disconnectWith(tr("OBS negotiated an unsupported WebSocket version."));
                return;
            }
            m_phase = Phase::Ready;
            m_status->setText(tr("Connected. Checking stream status…"));
            request("GetStreamStatus");
            m_refresh.start();
            return;
        }

        if (m_phase != Phase::Ready || op != 7 || m_pending.isEmpty() ||
            data.value("requestId").toString() != m_pending ||
            data.value("requestType").toString() != m_requestType) return;

        m_deadline.stop();
        m_pending.clear();
        const auto status = data.value("requestStatus").toObject();
        const bool ok = status.value("result").toBool();
        if (m_requestType != "GetStreamStatus") {
            if (!ok) m_commandError = m_requestType == "StartStream" ?
                tr("OBS could not start the broadcast. Check the streaming setup in OBS.") :
                tr("OBS could not stop the broadcast. Check OBS.");
            if (!ok) m_changing = false;
            request("GetStreamStatus");
            return;
        }

        const auto stream = data.value("responseData").toObject();
        const auto active = stream.value("outputActive");
        m_haveStatus = ok && active.isBool();
        m_active = active.toBool();
        if (m_changing && m_haveStatus && m_active == m_expectActive) {
            m_changing = false;
        } else if (m_changing && m_changeClock.hasExpired(10000)) {
            m_changing = false;
            m_commandError = tr("OBS did not confirm the change. Check OBS before retrying.");
        }
        if (m_changing) {
            updateButtons();
            return;
        }
        if (m_haveStatus) {
            const auto state = !m_active ? tr("OBS is not streaming.") :
                stream.value("outputReconnecting").toBool() ? tr("OBS is reconnecting to the streaming service.") :
                tr("OBS is broadcasting.");
            m_status->setText(m_commandError.isEmpty() ? state : m_commandError + QLatin1Char(' ') + state);
        } else {
            m_status->setText(tr("Could not verify the current stream state. Check OBS."));
        }
        updateButtons();
    }

    QWebSocket m_socket;
    QTimer m_deadline, m_refresh;
    Phase m_phase = Phase::Idle;
    QString m_pending, m_requestType, m_commandError;
    QElapsedTimer m_changeClock;
    bool m_haveStatus = false, m_active = false, m_changing = false, m_expectActive = false;
    QSpinBox *m_port = nullptr;
    QLineEdit *m_password = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_connect = nullptr, *m_start = nullptr, *m_end = nullptr;
};
}

void showObsBroadcastDialog(QWidget *parent) {
    BroadcastDialog dialog(parent);
    dialog.exec();
}
