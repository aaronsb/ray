#pragma once
#include <QString>
#include <functional>

class QMainWindow;
class QMenu;

// A dock for each panel that a module of the generator brings, closed at first
// and listed in the menu. `address` tells where the camera is, as place.h
// writes it. It is asked four times a second while a panel is open. The panel is
// worked out on one of two threads for all of them. A closed one has no timer.
// `chosen` tells what is picked on a panel, by its id, where a panel has choices.
void addPanels(QMainWindow* window, QMenu* menu, std::function<QString()> address, std::function<QString(const QString&)> chosen = {});
