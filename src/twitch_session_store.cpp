#include "twitch_session_store.hpp"
#include "twitch_session.hpp"
#include "twitch_client_id.hpp"

#include <QCoreApplication>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace {
constexpr auto serviceName = "dev.nbl.twitchnative.oauth.device-refresh.v1";

struct CFHandle {
    CFTypeRef value = nullptr;
    ~CFHandle() { if (value) CFRelease(value); }
};

struct Query {
    CFMutableDictionaryRef data = nullptr;
    Query(const QByteArray &client, const QString &user) {
        if (QCoreApplication::instance() &&
            QCoreApplication::instance()->property("disableTwitchSessionPersistence").toBool())
            return;
        if (!isTwitchClientId(QString::fromLatin1(client)) || !TwitchSession::validUserId(user))
            return;
        data = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                        &kCFTypeDictionaryValueCallBacks);
        if (!data) return;
        const auto account = client + ':' + user.toLatin1();
        CFHandle service{CFStringCreateWithCString(nullptr, serviceName, kCFStringEncodingUTF8)};
        CFHandle identity{CFStringCreateWithCString(nullptr, account.constData(), kCFStringEncodingUTF8)};
        if (!service.value || !identity.value) {
            CFRelease(data);
            data = nullptr;
            return;
        }
        CFDictionarySetValue(data, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(data, kSecAttrService, service.value);
        CFDictionarySetValue(data, kSecAttrAccount, identity.value);
        CFDictionarySetValue(data, kSecAttrSynchronizable, kCFBooleanFalse);
    }
    ~Query() { if (data) CFRelease(data); }
};

TwitchSession::StoreStatus result(OSStatus status) {
    if (status == errSecSuccess) return TwitchSession::StoreStatus::Ok;
    if (status == errSecItemNotFound) return TwitchSession::StoreStatus::Missing;
    return TwitchSession::StoreStatus::Unavailable;
}
} // namespace
#endif

namespace TwitchSession {
StoredToken loadRefresh(const QByteArray &client, const QString &user) {
#ifdef Q_OS_MACOS
    Query query(client, user);
    if (!query.data) return {StoreStatus::Unavailable, {}};
    CFDictionarySetValue(query.data, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query.data, kSecMatchLimit, kSecMatchLimitOne);
    CFHandle value;
    const auto status = result(SecItemCopyMatching(query.data, &value.value));
    if (status != StoreStatus::Ok) return {status, {}};
    if (!value.value || CFGetTypeID(value.value) != CFDataGetTypeID())
        return {StoreStatus::Unavailable, {}};
    auto data = static_cast<CFDataRef>(value.value);
    const auto length = CFDataGetLength(data);
    if (length < 1 || length > 2048) return {StoreStatus::Unavailable, {}};
    QByteArray token(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), length);
    return validRefresh(token) ? StoredToken{StoreStatus::Ok, std::move(token)}
                               : StoredToken{StoreStatus::Unavailable, {}};
#else
    Q_UNUSED(client);
    Q_UNUSED(user);
    return {StoreStatus::Unavailable, {}};
#endif
}

StoreStatus storeRefresh(const QByteArray &client, const QString &user, const QByteArray &refresh) {
#ifdef Q_OS_MACOS
    Query query(client, user);
    if (!query.data || !validRefresh(refresh)) return StoreStatus::Unavailable;
    CFHandle token{CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(refresh.constData()), refresh.size())};
    if (!token.value) return StoreStatus::Unavailable;
    const void *keys[] = {kSecValueData};
    const void *values[] = {token.value};
    CFHandle update{CFDictionaryCreate(nullptr, keys, values, 1,
                                       &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)};
    if (!update.value) return StoreStatus::Unavailable;
    auto status = SecItemUpdate(query.data, static_cast<CFDictionaryRef>(update.value));
    if (status == errSecItemNotFound) {
        CFDictionarySetValue(query.data, kSecValueData, token.value);
        CFDictionarySetValue(query.data, kSecAttrLabel, CFSTR("Stream Desk sign-in"));
        status = SecItemAdd(query.data, nullptr);
    }
    return result(status);
#else
    Q_UNUSED(client);
    Q_UNUSED(user);
    Q_UNUSED(refresh);
    return StoreStatus::Unavailable;
#endif
}

StoreStatus deleteRefresh(const QByteArray &client, const QString &user) {
#ifdef Q_OS_MACOS
    Query query(client, user);
    return query.data ? result(SecItemDelete(query.data)) : StoreStatus::Unavailable;
#else
    Q_UNUSED(client);
    Q_UNUSED(user);
    return StoreStatus::Missing;
#endif
}
} // namespace TwitchSession
