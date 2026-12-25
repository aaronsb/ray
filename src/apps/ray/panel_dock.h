#pragma once
#include <QString>
#include <functional>

class QMainWindow;
class QMenu;

// A dock for each panel that a module of the generator brings, closed at first
// and listed in the menu. `address` tells where the camera is, as place.h
// writes it. It is asked four times a second while a panel is open. The panel is
// worked out on a thread of its own. A closed one has no timer and no thread.
void addPanels(QMainWindow* window, QMenu* menu, std::function<QString()> address);
