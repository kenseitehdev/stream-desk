#pragma once
#include <QByteArray>
#include <QString>

namespace TwitchSession {
enum class StoreStatus { Ok, Missing, Unavailable };
struct StoredToken { StoreStatus status; QByteArray refresh; };
StoredToken loadRefresh(const QByteArray &client, const QString &user);
StoreStatus storeRefresh(const QByteArray &client, const QString &user, const QByteArray &refresh);
StoreStatus deleteRefresh(const QByteArray &client, const QString &user);
}
