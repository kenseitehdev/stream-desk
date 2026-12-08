#include "opgg_window.hpp"
bool openInstalledOpgg() { return false; }
QRect installedOpggBounds() { return {}; }
OpggPlacement placeInstalledOpgg(const QRect &) { return OpggPlacement::NoWindow; }
void requestOpggWindowPermission() {}
