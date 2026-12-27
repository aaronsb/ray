#pragma once

class QWindow;
class SceneSession;
class ViewerLink;

// A standalone window can be a client of the same command session as the
// terminal. In the scene editor the existing command bar owns its shortcuts.
void installPalette(QWindow& window, SceneSession& session, ViewerLink& viewer);
