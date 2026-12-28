#include "viewer_link.h"
#include "viewer.h"
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QMouseEvent>

namespace {
class ViewerMenu final : public QObject {
    Viewer& viewer;
    ViewerLink& link;
public:
    ViewerMenu(Viewer& v, ViewerLink& l) : QObject(&l), viewer(v), link(l) { qApp->installEventFilter(this); }
private:
    void context(RayWindow* window, QMouseEvent* mouse) {
        auto* renderer = window->renderer();
        const auto id = renderer->guideAt(mouse->position());
        auto* menu = new QMenu;
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setAttribute(Qt::WA_QuitOnClose,false);
        menu->setStyleSheet("QMenu {background:#07090d; color:#d6d6cc; border:1px solid #3d4653; padding:6px; font-family:monospace}"
                            "QMenu::item {padding:6px 24px; border-bottom:1px solid transparent}"
                            "QMenu::item:selected {background:#3d4653; border-bottom-color:#ff6b4a}"
                            "QMenu::separator {height:1px; background:#3d4653; margin:6px}");
        connect(window,&QObject::destroyed,menu,&QMenu::close);
        // The surface may outlive the scene that supplied these actions.
        connect(window,&RayWindow::firstFrame,menu,&QMenu::close);
        const auto command = [this,menu,window](const QString& label,const QString& text) {
            menu->addAction(label,this,[this,text,window] {
                if (viewer.window() != window || !window->showingScene()) return;
                if (link.attached() && !text.contains('\n') && !text.contains('\r')) link.socket.write(text.toUtf8()+"\n");
            });
        };
        if (!id.isEmpty()) {
            menu->addAction("Select " + id,window,[window,id]{
                if (window->showingScene()) window->renderer()->selectGuide(id);
            });
            if (link.attached()) {
                for (const auto& action : link.actions.value(id).toArray()) {
                    const auto item = action.toObject();
                    command(item["label"].toString(),item["command"].toString());
                }
            }
            menu->addSeparator();
        }
        if (link.attached() && link.mapped) {
            const bool on = renderer->hasOverlay();
            command(on ? "Hide Standpoint" : "Show Standpoint",on ? "ray overlay standpoint off" : "ray overlay standpoint on");
        }
        menu->addAction("Copy camera report",window,[window]{
            if (window->showingScene()) QApplication::clipboard()->setText(window->renderer()->whereAmI());
        });
        menu->addAction("Resume mouse look",window,[window]{ if (window->showingScene()) window->resumeLook(); });
        menu->popup(mouse->globalPosition().toPoint());
    }
    bool eventFilter(QObject* on, QEvent* e) override {
        if (e->type() == QEvent::MouseButtonPress && on == viewer.window()) {
            auto* mouse = static_cast<QMouseEvent*>(e);
            auto* w = viewer.window();
            if (mouse->button() == Qt::RightButton && w->showingScene() && w->renderer()->hudLevel() &&
                w->renderer()->walking() && !w->looking() && w->gesture().controls.button != Qt::RightButton) {
                context(w,mouse);
                return true;
            }
        }
        return false;
    }
};
}

void installViewerMenu(Viewer& viewer, ViewerLink& link) { new ViewerMenu(viewer,link); }
