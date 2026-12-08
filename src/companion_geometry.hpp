#pragma once
#include <QRect>
#include <QtGlobal>

struct CompanionGeometry { QRect opgg; QRect twitch; };
inline CompanionGeometry companionGeometry(const QRect &space) {
    if (space.width() < 780 || space.height() < 390) return {};
    constexpr int gap = 12;
    const int width = qBound(350, space.width() * 29 / 100, 520);
    const int opggWidth = space.width() - width - gap;
    return {QRect(space.topLeft(), QSize(opggWidth, space.height())),
            QRect(space.x() + opggWidth + gap, space.y(), width, space.height())};
}
