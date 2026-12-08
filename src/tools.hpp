#pragma once
#include <QRegularExpression>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <optional>

enum class Service { Twitch, Opgg, Steam };

inline bool isServicePage(const QUrl &url, Service service) {
    if (url.scheme() != "https" || !url.userInfo().isEmpty() || url.port() != -1) return false;
    const QString host = url.host().toLower();
    switch (service) {
    case Service::Twitch: return host == "twitch.tv" || host.endsWith(".twitch.tv");
    case Service::Opgg: return host == "op.gg" || host == "www.op.gg";
    case Service::Steam: return host == "store.steampowered.com" || host == "steamcommunity.com";
    }
    return false;
}

inline std::optional<QUrl> championBuild(QString champion) {
    champion = champion.trimmed().toLower();
    champion.remove(QRegularExpression("[\\s'’.-]"));
    if (champion == "wukong") champion = "monkeyking";
    if (champion == "nunuandwillump") champion = "nunu";
    static const QRegularExpression slug("^[a-z0-9]{1,32}\\z");
    if (!slug.match(champion).hasMatch()) return {};
    return QUrl("https://op.gg/lol/champions/" + champion + "/build");
}

inline std::optional<QUrl> summonerProfile(const QString &region, QString id) {
    static const QStringList regions{"na", "euw", "eune", "kr", "br", "jp", "lan", "las",
                                     "oce", "tr", "ru", "ph", "sg", "th", "tw", "vn"};
    if (!regions.contains(region)) return {};
    id = id.trimmed();
    const auto split = id.split('#');
    if (split.size() != 2) return {};
    const auto name = split[0].trimmed();
    const auto tag = split[1].trimmed();
    static const QRegularExpression account("^[\\p{L}\\p{N} ._'’-]{1,32}\\z");
    static const QRegularExpression tagPattern("^[\\p{L}\\p{N}]{1,8}\\z");
    if (!account.match(name).hasMatch() || !tagPattern.match(tag).hasMatch()) return {};
    return QUrl::fromEncoded("https://op.gg/lol/summoners/" + region.toLatin1() + "/" +
                             QUrl::toPercentEncoding(name + "-" + tag));
}

inline std::optional<QUrl> steamSearch(QString term) {
    term = term.trimmed();
    if (term.isEmpty() || term.size() > 160) return {};
    QUrl url("https://store.steampowered.com/search/");
    QUrlQuery query;
    query.addQueryItem("term", QString::fromLatin1(QUrl::toPercentEncoding(term)));
    url.setQuery(query);
    return url;
}
