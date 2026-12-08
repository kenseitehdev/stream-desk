#include "twitch_session.hpp"
#include <cstdio>

int main() {
    using namespace TwitchSession;
    QJsonObject fixture{{"access_token", "first-access"}, {"refresh_token", "first%+refresh"},
                        {"expires_in", 14400}};
    const auto initial = parseTokens(fixture);
    if (!initial || initial->refresh != "first%+refresh" || initial->seconds != 14400) return 1;
    fixture["refresh_token"] = "rotated/refresh";
    if (!parseTokens(fixture) || parseTokens(fixture)->refresh == initial->refresh) return 2;
    fixture["refresh_token"] = "bad\r\nrefresh";
    if (parseTokens(fixture) || parseTokens(QJsonObject{})) return 3;
    if (refreshFailure(400, QJsonObject{{"message", "Invalid refresh token"}}) != RefreshFailure::Reauthorize ||
        refreshFailure(401, {}) != RefreshFailure::Reauthorize ||
        refreshFailure(429, {}) != RefreshFailure::Retry ||
        refreshFailure(503, {}) != RefreshFailure::Retry ||
        refreshFailure(0, {}) != RefreshFailure::Retry) return 4;
    if (refreshDelayMs(14400) != 14280000 || refreshDelayMs(30) != 23000 ||
        retryDelayMs(0) != 5000 || retryDelayMs(120000) != 120000 ||
        !validUserId("9182") || validUserId("x9182")) return 5;
    return 0;
}
