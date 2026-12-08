#pragma once
#include <QRegularExpression>
#include <QString>
#include <QUrl>
#include <optional>

struct Target {
    QString key;
    bool video = false;
    QString label() const { return video ? QStringLiteral("VOD ") + key : key; }
    QString stored() const { return video ? QStringLiteral("https://www.twitch.tv/videos/") + key : key; }
    QUrl url() const {
        return QUrl(QStringLiteral("https://www.twitch.tv/") +
                    (video ? QStringLiteral("videos/") : QString()) + key);
    }
};

inline std::optional<Target> parseTarget(QString input) {
    static const QRegularExpression login(QStringLiteral("^[a-zA-Z0-9_]{1,25}\\z"));
    static const QRegularExpression video(QStringLiteral("^/videos/([0-9]{1,20})/?\\z"));
    input = input.trimmed();
    if (input.startsWith('@')) input.remove(0, 1);
    if (login.match(input).hasMatch()) return Target{input.toLower()};
    if (!input.contains(QStringLiteral("://"))) input.prepend(QStringLiteral("https://"));
    const QUrl url(input, QUrl::StrictMode);
    const auto host = url.host().toLower();
    if (!url.isValid() || url.scheme() != QStringLiteral("https") || url.port() != -1 ||
        !url.userInfo().isEmpty() || (host != QStringLiteral("www.twitch.tv") &&
        host != QStringLiteral("twitch.tv") && host != QStringLiteral("m.twitch.tv"))) return {};
    const QString path = url.path();
    const auto vod = video.match(path);
    if (vod.hasMatch()) return Target{vod.captured(1), true};
    auto name = path.mid(1);
    if (name.endsWith('/')) name.chop(1);
    if (login.match(name).hasMatch()) return Target{name.toLower()};
    return {};
}
