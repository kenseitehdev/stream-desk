#pragma once

#include <QColor>
#include <QString>

class QWidget;

struct Appearance {
    QColor background{"#16131f"};
    QColor text{"#f0eaf7"};
    QColor accent{"#8350c6"};
    int opacity = 100;
};

QColor parseAppearanceColor(QString input);
Appearance loadAppearance();
void saveAppearance(const Appearance &appearance);
QString appearanceStyle(const Appearance &appearance);
void applyAppearance(QWidget *window, const Appearance &appearance);
void openAppearance(QWidget *window);
