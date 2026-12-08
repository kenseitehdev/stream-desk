#pragma once
#include <QRect>

enum class OpggPlacement { Arranged, PermissionNeeded, NoWindow, CouldNotResize };
bool openInstalledOpgg();
QRect installedOpggBounds();
OpggPlacement placeInstalledOpgg(const QRect &frame);
void requestOpggWindowPermission();
