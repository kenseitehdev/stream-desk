#pragma once
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <algorithm>

struct LiveAlertEntry {
    QString login, display, title;
    QDateTime started;
};

// Consume complete successful snapshots only. A stream ID prevents duplicate
// notices if viewer-count ordering briefly hid an entry during pagination.
class LiveAlertTracker {
public:
    void reset() {
        baseline = {};
        seen.clear();
    }
    QList<LiveAlertEntry> update(const QHash<QString, LiveAlertEntry> &snapshot, const QDateTime &now) {
        QList<LiveAlertEntry> changes;
        for (auto it = snapshot.cbegin(); it != snapshot.cend(); ++it) {
            if (seen.contains(it.key())) continue;
            seen.insert(it.key());
            const auto &stream = it.value();
            if (baseline.isValid() && stream.started.isValid() && stream.started >= baseline &&
                stream.started <= now)
                changes.append(stream);
        }
        if (!baseline.isValid()) baseline = now;
        std::sort(changes.begin(), changes.end(), [](const auto &a, const auto &b) {
            if (a.started != b.started) return a.started > b.started;
            return a.login < b.login;
        });
        return changes;
    }
private:
    QDateTime baseline;
    QSet<QString> seen;
};
