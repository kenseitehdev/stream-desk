#include "twitch_discovery.hpp"
#include "target.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <utility>

namespace {

enum class View { Channels, Categories, TopLive, TopCategories, CategoryLive };

QString clipped(const QJsonObject &row, const QString &key, qsizetype limit = 200) {
    auto text = row.value(key).toString().left(limit);
    text.replace('\n', ' ').replace('\r', ' ').replace('\t', ' ');
    return text.trimmed();
}

class Discovery final : public QDialog {
public:
    Discovery(QWidget *parent, bool browse, TwitchDiscoveryQuery query,
              std::function<void(const QString &)> watch)
        : QDialog(parent), request(std::move(query)), play(std::move(watch)), browseMode(browse),
          view(browse ? View::TopLive : View::Channels) {
        setAttribute(Qt::WA_DeleteOnClose);
        setObjectName(browse ? "twitchBrowseDialog" : "twitchSearchDialog");
        setWindowTitle(browse ? "Browse Twitch" : "Search Twitch");
        resize(760, 480);
        auto *layout = new QVBoxLayout(this);
        auto *heading = new QLabel(browse ? "Browse Twitch" : "Search Twitch", this);
        heading->setObjectName("panelHeading");
        layout->addWidget(heading);
        auto *nav = new QHBoxLayout;
        auto *group = new QButtonGroup(this);
        for (auto *button : {&channels, &categories}) {
            button->setCheckable(true);
            group->addButton(button);
            nav->addWidget(button);
        }
        channels.setText(browse ? "Top Live" : "Channels");
        channels.setObjectName("discoveryChannels");
        categories.setText(browse ? "Top Categories" : "Categories");
        categories.setObjectName("discoveryCategories");
        channels.setChecked(true);
        nav->addStretch();
        back.setObjectName("discoveryBack");
        nav->addWidget(&back);
        back.hide();
        layout->addLayout(nav);

        auto *searchRow = new QHBoxLayout;
        input.setObjectName("discoverySearchInput");
        input.setMaxLength(100);
        input.setPlaceholderText("Channel name, @handle, or Twitch URL");
        input.setAccessibleName("Search term");
        submit.setObjectName("discoverySearchSubmit");
        liveOnly.setObjectName("discoveryLiveOnly");
        searchRow->addWidget(&input, 1);
        searchRow->addWidget(&submit);
        searchRow->addWidget(&liveOnly);
        layout->addLayout(searchRow);

        status.setObjectName("discoveryStatus");
        status.setTextFormat(Qt::PlainText);
        status.setWordWrap(true);
        status.setText(browse ? "Loading current streams…" : "Enter a channel name or choose Categories.");
        layout->addWidget(&status);
        results.setObjectName("discoveryResults");
        results.setAccessibleName("Twitch results");
        results.setRootIsDecorated(false);
        results.setAlternatingRowColors(true);
        results.setUniformRowHeights(true);
        results.setSelectionMode(QAbstractItemView::SingleSelection);
        results.setSelectionBehavior(QAbstractItemView::SelectRows);
        results.setTextElideMode(Qt::ElideRight);
        results.setColumnCount(3);
        results.header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        results.header()->setSectionResizeMode(1, QHeaderView::Stretch);
        results.header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        results.header()->setStretchLastSection(false);
        layout->addWidget(&results, 1);

        auto *actions = new QHBoxLayout;
        activate.setObjectName("discoveryActivate");
        refresh.setObjectName("discoveryRefresh");
        more.setObjectName("discoveryMore");
        actions->addWidget(&activate);
        actions->addStretch();
        actions->addWidget(&refresh);
        actions->addWidget(&more);
        layout->addLayout(actions);

        connect(&channels, &QPushButton::clicked, this, [this] { chooseType(false); });
        connect(&categories, &QPushButton::clicked, this, [this] { chooseType(true); });
        connect(&back, &QPushButton::clicked, this, [this] {
            view = previous;
            selectedCategoryId.clear();
            selectedCategoryName.clear();
            resetPage();
        });
        connect(&submit, &QPushButton::clicked, this, [this] { search(); });
        connect(&input, &QLineEdit::returnPressed, this, [this] { search(); });
        connect(&input, &QLineEdit::textChanged, this, [this] { updateControls(); });
        connect(&liveOnly, &QCheckBox::toggled, this, [this] {
            if (view == View::Channels && !submittedTerm.isEmpty()) resetPage();
        });
        connect(&refresh, &QPushButton::clicked, this, [this] { resetPage(); });
        connect(&more, &QPushButton::clicked, this, [this] { loadPage(true); });
        connect(&activate, &QPushButton::clicked, this, [this] { openRow(results.currentItem()); });
        connect(&results, &QTreeWidget::itemActivated, this,
                [this](QTreeWidgetItem *item) { openRow(item); });
        connect(&results, &QTreeWidget::itemSelectionChanged, this, [this] { updateControls(); });
        for (auto *button : {&channels, &categories, &back, &submit, &activate, &refresh, &more})
            button->setAutoDefault(false);
        configureView();
        updateControls();
    }

    void start() { if (browseMode) resetPage(); else input.setFocus(); }

private:
    static constexpr int ValueRole = Qt::UserRole;
    static constexpr int LiveRole = Qt::UserRole + 1;
    static constexpr int NameRole = Qt::UserRole + 2;

    bool categoryList() const { return view == View::Categories || view == View::TopCategories; }
    bool searchList() const { return view == View::Categories || view == View::Channels; }
    bool canQuery() const { return !searchList() || !submittedTerm.isEmpty(); }

    void configureView() {
        const bool categoryStreams = view == View::CategoryLive;
        const bool showSearch = !browseMode && !categoryStreams;
        input.setVisible(showSearch);
        submit.setVisible(showSearch);
        liveOnly.setVisible(showSearch && view == View::Channels);
        back.setVisible(categoryStreams);
        if (categoryStreams) {
            channels.setChecked(false); // the Categories tab stays selected below
            categories.setChecked(true);
        }
        input.setPlaceholderText(view == View::Categories ? "Search for categories"
                                                          : "Channel name, @handle, or Twitch URL");
        results.setHeaderLabels(categoryList()
            ? QStringList{"Category", "Action", ""}
            : QStringList{"Channel", "Stream / Category", view == View::Channels ? "Status" : "Viewers"});
        results.setColumnHidden(2, categoryList());
        results.header()->setMaximumSectionSize(275);
    }

    void chooseType(bool category) {
        const auto next = category ? (browseMode ? View::TopCategories : View::Categories)
                                   : (browseMode ? View::TopLive : View::Channels);
        if (next == view) return;
        view = next;
        selectedCategoryId.clear();
        selectedCategoryName.clear();
        if (!browseMode) submittedTerm = input.text().trimmed();
        resetPage();
    }

    void search() {
        if (!searchList()) return;
        submittedTerm = input.text().trimmed();
        resetPage();
    }

    void resetPage() {
        ++serial;
        busy = false;
        cursor.clear();
        seenCursors.clear();
        seenRows.clear();
        results.clear();
        configureView();
        if (canQuery()) {
            const auto lower = submittedTerm.toLower();
            const bool explicitAddress = lower.startsWith('@') || lower.contains("://") ||
                lower.startsWith("twitch.tv/") || lower.startsWith("www.twitch.tv/") ||
                lower.startsWith("m.twitch.tv/");
            if (view == View::Channels && explicitAddress) {
                const auto target = parseTarget(submittedTerm);
                if (!target || target->video) {
                    status.setText(target && target->video ? "That is a VOD link. Paste it in Watch to play it."
                                                           : "Enter a valid Twitch channel URL or @handle.");
                    updateControls();
                    return;
                }
                loadExactChannel(target->key);
            } else {
                loadPage(false);
            }
        } else {
            status.setText(view == View::Categories ? "Enter a category name." : "Enter a channel name.");
            updateControls();
        }
    }

    void loadExactChannel(const QString &login) {
        busy = true;
        const int id = ++serial;
        status.setText("Looking up @" + login + "…");
        updateControls();
        QUrlQuery find;
        find.addQueryItem("login", login);
        const QPointer<Discovery> alive(this);
        request("users", find, [alive, id, login](int code, QJsonObject payload) {
            if (!alive || alive->serial != id) return;
            if (code != 200 || !payload.value("data").isArray()) {
                alive->receive(code, payload, false);
                return;
            }
            QJsonObject user;
            for (const auto &value : payload.value("data").toArray()) {
                const auto row = value.toObject();
                if (row.value("login").toString() == login) { user = row; break; }
            }
            if (user.isEmpty()) {
                alive->busy = false;
                alive->status.setText("Twitch didn't find a channel named @" + login + ".");
                alive->updateControls();
                return;
            }
            QUrlQuery live;
            live.addQueryItem("user_login", login);
            const QString name = clipped(user, "display_name", 100);
            alive->request("streams", live, [alive, id, login, name](int streamCode, QJsonObject streams) {
                if (!alive || alive->serial != id) return;
                const bool known = streamCode == 200 && streams.value("data").isArray();
                QJsonObject profile{{"broadcaster_login", login}, {"display_name", name}};
                if (known) {
                    for (const auto &value : streams.value("data").toArray()) {
                        const auto row = value.toObject();
                        if (row.value("user_login").toString() != login) continue;
                        profile.insert("is_live", true);
                        profile.insert("title", clipped(row, "title"));
                        profile.insert("game_name", clipped(row, "game_name", 100));
                        break;
                    }
                }
                alive->busy = false;
                const bool liveNow = profile.value("is_live").toBool();
                if (!alive->liveOnly.isChecked() || liveNow) {
                    alive->addChannel(profile);
                    if (!known && alive->results.topLevelItemCount())
                        alive->results.topLevelItem(0)->setText(2, "Unknown");
                }
                alive->status.setText(!known ? "Found @" + login + ", but Twitch couldn't verify its live status."
                    : liveNow ? "Found @" + login + " · Live"
                    : "Found @" + login + " · Offline");
                alive->updateControls();
            });
        });
    }

    void loadPage(bool append) {
        if (busy || !canQuery() || (append && cursor.isEmpty())) return;
        busy = true;
        const int id = ++serial;
        QUrlQuery query;
        query.addQueryItem("first", "30");
        if (append) query.addQueryItem("after", QString::fromLatin1(QUrl::toPercentEncoding(cursor)));
        QString endpoint;
        switch (view) {
        case View::Channels:
            endpoint = "search/channels";
            query.addQueryItem("live_only", liveOnly.isChecked() ? "true" : "false");
            break;
        case View::Categories: endpoint = "search/categories"; break;
        case View::TopCategories: endpoint = "games/top"; break;
        case View::TopLive: endpoint = "streams"; break;
        case View::CategoryLive:
            endpoint = "streams";
            query.addQueryItem("game_id", selectedCategoryId);
            break;
        }
        if (searchList())
            query.addQueryItem("query", QString::fromLatin1(QUrl::toPercentEncoding(submittedTerm)));
        status.setText(append ? "Loading more results…" : view == View::CategoryLive
            ? "Finding live streams in " + selectedCategoryName + "…" : "Loading from Twitch…");
        updateControls();
        const QPointer<Discovery> alive(this);
        request(endpoint, query, [alive, id, append](int code, QJsonObject payload) {
            if (alive && alive->serial == id)
                alive->receive(code, payload, append);
        });
    }

    void receive(int code, const QJsonObject &payload, bool append) {
        busy = false;
        if (code != 200 || !payload.value("data").isArray()) {
            const QString problem = code == 401 ? "Twitch authorization expired. Sign in again."
                : code == 429 ? "Twitch rate limit reached. Try again shortly."
                : code == 0 ? "Couldn't reach Twitch."
                : "Twitch couldn't load these results.";
            status.setText(problem + (append ? " The previous page is still shown." : QString{}));
            updateControls();
            return;
        }
        for (const auto &value : payload.value("data").toArray()) {
            const auto row = value.toObject();
            if (categoryList()) addCategory(row); else addChannel(row);
        }
        const auto next = payload.value("pagination").toObject().value("cursor").toString();
        cursor.clear();
        if (!next.isEmpty() && next.size() <= 4096 && !seenCursors.contains(next)) {
            seenCursors.insert(next);
            cursor = next;
        }
        const int count = results.topLevelItemCount();
        if (count == 0 && cursor.isEmpty())
            status.setText(view == View::CategoryLive ? "No live streams in " + selectedCategoryName + "."
                                                     : "No matching results.");
        else if (view == View::CategoryLive)
            status.setText(QString("%1 · %2 loaded").arg(selectedCategoryName).arg(count));
        else
            status.setText(QString("%1 %2 loaded").arg(count).arg(categoryList()
                ? (count == 1 ? "category" : "categories")
                : (count == 1 ? "channel" : "channels")));
        updateControls();
    }

    void addCategory(const QJsonObject &row) {
        static const QRegularExpression idFormat("^[0-9]{1,24}\\z");
        const auto id = row.value("id").toString();
        const auto name = clipped(row, "name", 100);
        if (!idFormat.match(id).hasMatch() || name.isEmpty() || seenRows.contains(id)) return;
        seenRows.insert(id);
        auto *item = new QTreeWidgetItem(&results, {name, "Browse live streams"});
        item->setData(0, ValueRole, id);
        item->setData(0, NameRole, name);
    }

    void addChannel(const QJsonObject &row) {
        const bool searching = view == View::Channels;
        const auto login = row.value(searching ? "broadcaster_login" : "user_login").toString();
        const auto target = parseTarget(login);
        if (!target || target->video || target->key != login || seenRows.contains(login)) return;
        seenRows.insert(login);
        const bool live = !searching || row.value("is_live").toBool();
        const auto name = clipped(row, searching ? "display_name" : "user_name", 100);
        const auto title = clipped(row, "title");
        const auto category = clipped(row, "game_name", 100);
        const auto viewerCount = row.value("viewer_count");
        const QString statusText = searching ? (live ? "LIVE" : "Offline")
            : viewerCount.isDouble() && viewerCount.toInteger(-1) >= 0
                ? QLocale().toString(viewerCount.toInteger()) : "—";
        const QString display = name.isEmpty() || name == login ? "@" + login
            : name + "  (@" + login + ")";
        const QString details = live && !title.isEmpty()
            ? title + (category.isEmpty() ? QString{} : " · " + category)
            : live && !category.isEmpty() ? category : "—";
        auto *item = new QTreeWidgetItem(&results, {display, details, statusText});
        item->setData(0, ValueRole, login);
        item->setData(0, LiveRole, live);
        item->setToolTip(0, display.toHtmlEscaped());
        item->setToolTip(1, details.toHtmlEscaped());
    }

    void openRow(QTreeWidgetItem *item) {
        if (!item) return;
        const auto value = item->data(0, ValueRole).toString();
        if (value.isEmpty()) return;
        if (categoryList()) {
            previous = view;
            selectedCategoryId = value;
            selectedCategoryName = item->data(0, NameRole).toString();
            view = View::CategoryLive;
            resetPage();
        } else if (item->data(0, LiveRole).toBool()) {
            const auto watch = play;
            close();
            if (watch) watch(value);
        }
    }

    void updateControls() {
        const auto *item = results.currentItem();
        const bool available = item && (categoryList() || item->data(0, LiveRole).toBool());
        activate.setText(categoryList() ? "Browse Category" : "Watch Live");
        activate.setEnabled(available);
        activate.setToolTip(item && !available ? "No confirmed live stream for this channel." : "");
        submit.setEnabled(!input.text().trimmed().isEmpty());
        refresh.setEnabled(!busy && canQuery());
        more.setEnabled(!busy && !cursor.isEmpty());
        more.setVisible(!cursor.isEmpty());
    }

    TwitchDiscoveryQuery request;
    std::function<void(const QString &)> play;
    bool browseMode;
    View view, previous = View::TopCategories;
    QString submittedTerm, selectedCategoryId, selectedCategoryName, cursor;
    QSet<QString> seenCursors, seenRows;
    int serial = 0;
    bool busy = false;
    QLabel status;
    QLineEdit input;
    QCheckBox liveOnly{"Live only"};
    QPushButton channels, categories, back{"Back to Categories"}, submit{"Search"}, activate,
                refresh{"Refresh"}, more{"Load More"};
    QTreeWidget results;
};

} // namespace

void openTwitchDiscovery(QWidget *parent, bool browse, TwitchDiscoveryQuery query,
                         std::function<void(const QString &)> watch) {
    if (!query) return;
    const auto name = browse ? QString("twitchBrowseDialog") : QString("twitchSearchDialog");
    if (parent) {
        for (auto *existing : parent->findChildren<QDialog *>(name, Qt::FindDirectChildrenOnly)) {
            if (!existing->isVisible()) continue;
            existing->raise();
            existing->activateWindow();
            return;
        }
    }
    auto *dialog = new Discovery(parent, browse, std::move(query), std::move(watch));
    dialog->show();
    dialog->start();
}
