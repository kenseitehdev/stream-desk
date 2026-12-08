#include "twitch_live_alerts.hpp"
#include <QCoreApplication>
#include <QDebug>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    LiveAlertTracker tracker;
    const auto now = QDateTime::fromString("2026-12-07T19:00:00Z", Qt::ISODate);
    const LiveAlertEntry old{"old", "Old", "", now.addSecs(-600)};
    const LiveAlertEntry fresh{"fresh", "Fresh", "Stream title", now.addSecs(30)};
    const LiveAlertEntry newer{"newer", "Newer", "", now.addSecs(45)};
    if (!tracker.update({{"old-stream", old}}, now).isEmpty())
        return 1; // App start must be silent.
    const auto added = tracker.update({{"old-stream", old}, {"stream-a", fresh}, {"stream-b", newer}},
                                      now.addSecs(60));
    if (added.size() != 2 || added[0].login != "newer" || added[1].login != "fresh")
        return 2;
    if (!tracker.update({}, now.addSecs(120)).isEmpty() ||
        !tracker.update({{"stream-a", fresh}}, now.addSecs(180)).isEmpty())
        return 3; // Pagination jitter must not cause duplicate alerts.
    const LiveAlertEntry stale{"newfollow", "New Follow", "", now.addSecs(-300)};
    if (!tracker.update({{"hidden-old", stale}}, now.addSecs(240)).isEmpty())
        return 4; // Newly following someone already live isn't a new broadcast.
    tracker.reset();
    if (!tracker.update({{"stream-a", fresh}}, now.addSecs(240)).isEmpty())
        return 5; // Reset on disabling/signing out must baseline again.
    const LiveAlertEntry restarted{"fresh", "Fresh", "Restarted", now.addSecs(270)};
    const auto result = tracker.update({{"stream-a", fresh}, {"stream-c", restarted}}, now.addSecs(300));
    if (result.size() != 1 || result.first().title != "Restarted") return 6;
    qInfo("Twitch live alert baseline, deduplication, account reset and restart checks passed.");
    return 0;
}
