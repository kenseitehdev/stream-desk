#include "twitch_discovery.hpp"
#include <QApplication>
#include <QDebug>
#include <QDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <vector>

struct Request {
    QString endpoint;
    QUrlQuery parameters;
    TwitchDiscoveryResult resolve;
};

static QJsonObject page(const QJsonArray &entries, const QString &cursor = {}) {
    return {{"data", entries}, {"pagination", QJsonObject{{"cursor", cursor}}}};
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QWidget parent;
    parent.setAttribute(Qt::WA_DontShowOnScreen);
    std::vector<Request> requests;
    QString watched;
    auto query = [&](const QString &path, const QUrlQuery &params, TwitchDiscoveryResult result) {
        requests.push_back({path, params, std::move(result)});
    };
    auto watch = [&](const QString &login) { watched = login; };
    openTwitchDiscovery(&parent, false, query, watch);
    auto *search = parent.findChild<QDialog *>("twitchSearchDialog");
    if (!search || !requests.empty()) return 1;
    auto *input = search->findChild<QLineEdit *>("discoverySearchInput");
    auto *results = search->findChild<QTreeWidget *>("discoveryResults");
    auto *submit = search->findChild<QPushButton *>("discoverySearchSubmit");
    auto *categories = search->findChild<QPushButton *>("discoveryCategories");
    auto *activate = search->findChild<QPushButton *>("discoveryActivate");
    auto *more = search->findChild<QPushButton *>("discoveryMore");
    if (!input || !results || !submit || !categories || !activate || !more) return 2;
    input->setText("Retro + Art?");
    submit->click();
    if (requests.size() != 1 || requests[0].endpoint != "search/channels" ||
        requests[0].parameters.query(QUrl::FullyEncoded) !=
            "first=30&live_only=false&query=Retro%20%2B%20Art%3F") return 3;
    categories->click();
    if (requests.size() != 2 || requests[1].endpoint != "search/categories") return 4;
    requests[0].resolve(200, page({QJsonObject{{"broadcaster_login", "stale"}}}));
    if (results->topLevelItemCount() != 0) return 5;
    const QJsonObject game{{"id", "1234"}, {"name", "Retro Art"}};
    requests[1].resolve(200, page({game}, "n+xt?"));
    if (results->topLevelItemCount() != 1 || more->isHidden()) return 6;
    more->click();
    if (requests.size() != 3 || !requests[2].parameters.query(QUrl::FullyEncoded).contains("after=n%2Bxt%3F")) {
        qWarning() << "Pagination request" << requests.size()
                   << (requests.size() >= 3 ? requests[2].parameters.query(QUrl::FullyEncoded) : QString{});
        return 7;
    }
    requests[2].resolve(429, {});
    if (results->topLevelItemCount() != 1 || !more->isEnabled()) return 8;
    more->click();
    if (requests.size() != 4) return 9;
    requests[3].resolve(200, page({game}, "n+xt?"));
    if (results->topLevelItemCount() != 1 || !more->isHidden()) return 10;
    results->setCurrentItem(results->topLevelItem(0));
    activate->click();
    if (requests.size() != 5 || requests[4].endpoint != "streams" ||
        requests[4].parameters.queryItemValue("game_id") != "1234") return 11;
    requests[4].resolve(200, page({QJsonObject{{"user_login", "goodchannel"}, {"user_name", "Good Channel"},
                                               {"viewer_count", 24}, {"title", "Actual stream"}}}));
    if (results->topLevelItemCount() != 1) return 12;
    results->setCurrentItem(results->topLevelItem(0));
    activate->click();
    if (watched != "goodchannel") return 13;

    openTwitchDiscovery(&parent, true, query, watch);
    auto *browse = parent.findChild<QDialog *>("twitchBrowseDialog");
    if (!browse || requests.size() != 6 || requests[5].endpoint != "streams" ||
        !browse->findChild<QLineEdit *>("discoverySearchInput")->isHidden()) return 14;
    browse->findChild<QPushButton *>("discoveryCategories")->click();
    if (requests.size() != 7 || requests[6].endpoint != "games/top") return 15;
    browse->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    requests[6].resolve(200, page({game})); // Late response after the widget was destroyed.
    openTwitchDiscovery(&parent, false, query, watch);
    search = parent.findChild<QDialog *>("twitchSearchDialog");
    input = search->findChild<QLineEdit *>("discoverySearchInput");
    results = search->findChild<QTreeWidget *>("discoveryResults");
    submit = search->findChild<QPushButton *>("discoverySearchSubmit");
    activate = search->findChild<QPushButton *>("discoveryActivate");
    const QJsonObject inactive{{"login", "dormant"}, {"display_name", "Dormant"}};
    input->setText("@DoRmAnT");
    submit->click();
    if (requests.size() != 8 || requests[7].endpoint != "users" ||
        requests[7].parameters.queryItemValue("login") != "dormant") return 16;
    // Resolve by moving the callback out first: this creates the inner request.
    auto usersReply = std::move(requests[7].resolve);
    usersReply(200, page({inactive}));
    if (requests.size() != 9 || requests[8].endpoint != "streams" ||
        requests[8].parameters.queryItemValue("user_login") != "dormant") return 17;
    requests[8].resolve(200, page({}));
    if (results->topLevelItemCount() != 1 || results->topLevelItem(0)->text(2) != "Offline") return 18;
    results->setCurrentItem(results->topLevelItem(0));
    if (activate->isEnabled()) return 19;
    input->setText("https://twitch.tv/DoRmAnT/");
    submit->click();
    if (requests.size() != 10 || requests[9].endpoint != "users" ||
        requests[9].parameters.queryItemValue("login") != "dormant") return 20;
    input->setText("https://twitch.tv/videos/12345");
    submit->click();
    if (requests.size() != 10 ||
        !search->findChild<QLabel *>("discoveryStatus")->text().contains("VOD")) return 21;
    requests[9].resolve(200, page({inactive})); // Invalid newer search cancels older valid reply.
    if (requests.size() != 10) return 22;
    qInfo("Twitch discovery: channel/category search, exact @handle/URL, pagination, stale response, Watch and Browse passed.");
}
