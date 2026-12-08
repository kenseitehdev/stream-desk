#pragma once
#include <QJsonObject>
#include <QUrlQuery>
#include <functional>

class QWidget;
using TwitchDiscoveryResult = std::function<void(int, QJsonObject)>;
using TwitchDiscoveryQuery = std::function<void(const QString &, const QUrlQuery &, TwitchDiscoveryResult)>;

// Queries must return on the GUI thread. The result callback is safe to
// complete after the discovery dialog has closed.
void openTwitchDiscovery(QWidget *parent, bool browse, TwitchDiscoveryQuery query,
                         std::function<void(const QString &)> watch);
