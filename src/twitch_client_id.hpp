#pragma once
#include <QRegularExpression>
#include <QSettings>
#include <QString>
#include <QVariant>

inline bool isTwitchClientId(const QString &id) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9]{1,128}\\z"));
    return pattern.match(id).hasMatch();
}

inline QString builtInTwitchClientId() {
#ifdef TWITCH_NATIVE_CLIENT_ID
    return QStringLiteral(TWITCH_NATIVE_CLIENT_ID);
#else
    return {};
#endif
}

inline QString configuredTwitchClientId() {
    if (const QString built = builtInTwitchClientId(); !built.isEmpty()) return built;
    const QString id = QSettings().value("twitch/clientId").toString();
    return isTwitchClientId(id) ? id : QString{};
}
