#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <optional>

namespace TwitchSession {

struct Tokens {
    QByteArray access, refresh;
    int seconds;
};

inline bool validUserId(const QString &id) {
    static const QRegularExpression pattern("^[0-9]{1,24}\\z");
    return pattern.match(id).hasMatch();
}

inline bool validRefresh(const QByteArray &token) {
    if (token.isEmpty() || token.size() > 2048) return false;
    for (const auto ch : token)
        if (ch <= 32 || ch >= 127) return false;
    return true;
}

inline std::optional<Tokens> parseTokens(const QJsonObject &json) {
    const auto access = json.value("access_token").toString().toUtf8();
    const auto refresh = json.value("refresh_token").toString().toUtf8();
    const int seconds = json.value("expires_in").toInt();
    static const QRegularExpression accessPattern("^[A-Za-z0-9_-]{1,300}\\z");
    if (!accessPattern.match(QString::fromLatin1(access)).hasMatch() ||
        !validRefresh(refresh) || seconds < 1 || seconds > 86400) return std::nullopt;
    return Tokens{access, refresh, seconds};
}

enum class RefreshFailure { Retry, Reauthorize };

inline RefreshFailure refreshFailure(int status, const QJsonObject &json) {
    const auto message = json.value("message").toString().toLower();
    const auto error = json.value("error").toString().toLower();
    if (status == 401 || status == 403 ||
        (status == 400 && (message.contains("invalid refresh token") ||
          message.contains("expired refresh token") || error == "invalid_grant" ||
          message == "invalid_grant"))) return RefreshFailure::Reauthorize;
    return RefreshFailure::Retry;
}

inline int refreshDelayMs(int expiresInSeconds) {
    const int lead = qMin(120, expiresInSeconds / 4);
    return qMax(1, expiresInSeconds - lead) * 1000;
}

inline int retryDelayMs(int previousDelay) {
    return previousDelay < 5000 ? 5000 : qMin(120000, previousDelay * 2);
}

} // namespace TwitchSession
