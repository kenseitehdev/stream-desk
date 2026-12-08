#include "obs_broadcast.hpp"

#include <QApplication>
#include <QDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>

#include <memory>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QWebSocketServer server("Fake OBS", QWebSocketServer::NonSecureMode);
    if (!server.listen(QHostAddress::LocalHost, 0)) return 1;

    bool active = false, identified = false, protocolError = false, completed = false;
    int starts = 0, stops = 0;
    std::unique_ptr<QWebSocket> peer;
    const auto send = [&](int op, const QJsonObject &data) {
        peer->sendTextMessage(QString::fromUtf8(
            QJsonDocument(QJsonObject{{"op", op}, {"d", data}}).toJson(QJsonDocument::Compact)));
    };

    QObject::connect(&server, &QWebSocketServer::newConnection, &app, [&] {
        peer.reset(server.nextPendingConnection());
        QObject::connect(peer.get(), &QWebSocket::textMessageReceived, &app, [&](const QString &text) {
            const auto frame = QJsonDocument::fromJson(text.toUtf8()).object();
            const int op = frame.value("op").toInt();
            const auto data = frame.value("d").toObject();
            if (op == 1 && !identified) {
                // Expected answer calculated independently with OpenSSL.
                identified = data.value("rpcVersion").toInt() == 1 &&
                    data.value("authentication").toString() == "1Ct943GAT+6YQUUX47Ia/ncufilbe6+oD6lY+5kaCu4=";
                if (!identified) protocolError = true;
                send(2, {{"negotiatedRpcVersion", 1}});
                return;
            }
            if (op != 6 || !identified) { protocolError = true; return; }
            const auto request = data.value("requestType").toString();
            if (request == "StartStream") { ++starts; active = true; }
            else if (request == "StopStream") { ++stops; active = false; }
            else if (request != "GetStreamStatus") { protocolError = true; return; }
            send(7, {{"requestId", data.value("requestId")}, {"requestType", request},
                     {"requestStatus", QJsonObject{{"result", true}, {"code", 100}}},
                     {"responseData", QJsonObject{{"outputActive", active}, {"outputReconnecting", false}}}});
        });
        send(0, {{"rpcVersion", 1},
                 {"authentication", QJsonObject{{"salt", "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI="},
                   {"challenge", "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY="}}}});
    });

    QTimer drive;
    drive.setInterval(15);
    int step = 0;
    QObject::connect(&drive, &QTimer::timeout, &app, [&] {
        auto *window = QApplication::activeModalWidget();
        if (!window) return;
        if (qobject_cast<QMessageBox *>(window)) return;
        auto *start = window->findChild<QPushButton *>("obsStart");
        auto *end = window->findChild<QPushButton *>("obsEnd");
        auto *status = window->findChild<QLabel *>("obsStatus");
        auto *password = window->findChild<QLineEdit *>("obsPassword");
        if (!start || !end || !status || !password) return;
        if (step == 0) {
            if (start->isEnabled() || end->isEnabled()) { protocolError = true; window->close(); return; }
            window->findChild<QSpinBox *>("obsPort")->setValue(server.serverPort());
            password->setText("supersecretpassword");
            ++step;
            window->findChild<QPushButton *>("obsConnect")->click();
        } else if (step == 1 && start->isEnabled()) {
            if (end->isEnabled() || !password->text().isEmpty()) { protocolError = true; window->close(); return; }
            ++step;
            QTimer::singleShot(30, &app, [&, answer = (step == 2 ? QMessageBox::Cancel : QMessageBox::Yes)] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                auto *button = box ? box->button(answer) : nullptr;
                if (!button) { protocolError = true; QApplication::closeAllWindows(); return; }
                ++step;
                button->click();
            });
            start->click();
        } else if (step == 3 && start->isEnabled()) {
            if (starts != 0) { protocolError = true; window->close(); return; }
            QTimer::singleShot(30, &app, [&, answer = (step == 2 ? QMessageBox::Cancel : QMessageBox::Yes)] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                auto *button = box ? box->button(answer) : nullptr;
                if (!button) { protocolError = true; QApplication::closeAllWindows(); return; }
                ++step;
                button->click();
            });
            start->click();
        } else if (step == 4 && end->isEnabled()) {
            if (starts != 1 || start->isEnabled() || !status->text().contains("broadcasting")) {
                protocolError = true; window->close(); return;
            }
            ++step;
            end->click();
        } else if (step == 5 && start->isEnabled()) {
            completed = stops == 1 && !active && status->text().contains("not streaming");
            window->close();
        }
    });
    QTimer::singleShot(10000, &app, [&] { QApplication::closeAllWindows(); });
    drive.start();
    showObsBroadcastDialog(nullptr);
    if (!completed || protocolError || !identified) {
        qWarning("OBS dialog test failed at step %d (start=%d, stop=%d)", step, starts, stops);
        return 2;
    }
    return 0;
}
