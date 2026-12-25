#include "panel_dock.h"
#include "place.h"
#include "../../parametric/land/panel.h"
#include <QAction>
#include <QDockWidget>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>

using parametric::Panel;
using parametric::PanelSource;

namespace {

QString text(const std::string& s) { return QString::fromStdString(s); }

class ChartView : public QWidget {
  public:
    std::optional<Panel::Chart> chart;
    ChartView() { setMinimumSize(300, 260), setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }

  protected:
    void paintEvent(QPaintEvent*) override {
        if (!chart) return;
        const auto& c = *chart;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int line = fontMetrics().height();
        const QRectF in(fontMetrics().horizontalAdvance("10,000") + 12, line + 4, width() - fontMetrics().horizontalAdvance("10,000") - 24, height() - 3.4 * line - 6);
        const auto at = [&](const Panel::Point& q) {
            return QPointF(in.left() + in.width() * (q.first - c.low.first) / (c.high.first - c.low.first), in.bottom() - in.height() * (q.second - c.low.second) / (c.high.second - c.low.second));
        };
        const auto path = [&](const std::vector<Panel::Point>& points) {
            QPainterPath out;
            for (size_t i = 0; i < points.size(); ++i) i ? out.lineTo(at(points[i])) : out.moveTo(at(points[i]));
            return out;
        };
        const QColor ink(0x15, 0x2e, 0x40), frame = palette().color(QPalette::WindowText);
        p.setClipRect(in);
        for (const auto& a : c.areas) p.fillPath(path(a.edge), QColor(QRgb(a.color)));
        for (const auto& l : c.lines) {
            p.setPen(QPen(QColor(QRgb(l.color)), l.name.empty() ? 2 : 4, l.arrow ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
            p.drawPath(path(l.points));
            if (!l.arrow || l.points.size() < 2) continue;
            const QPointF tip = at(l.points.back());
            const double way = tip.x() < at(l.points.front()).x() ? 9 : -9;
            p.setPen(Qt::NoPen), p.setBrush(QColor(QRgb(l.color)));
            p.drawPolygon(QPolygonF{tip, tip + QPointF(way, -5), tip + QPointF(way, 5)});
            p.setBrush(Qt::NoBrush);
        }
        const auto middle = [&](const QPointF& q, const QString& s) {
            const double w = fontMetrics().horizontalAdvance(s) / 2.;
            p.drawText(QPointF(std::clamp(q.x() - w, in.left() + 3, in.right() - 2 * w - 3), q.y()), s);
        };
        p.setPen(ink);
        for (const auto& a : c.areas) middle(at(a.label), text(a.name));
        for (const auto& m : c.marks) {
            p.setPen(Qt::NoPen), p.setBrush(QColor(QRgb(m.color))), p.drawEllipse(at(m.at), 5, 5);
            p.setBrush(Qt::NoBrush), p.setPen(QColor(QRgb(m.color)));
            const QPointF q = at(m.at);
            const double w = fontMetrics().horizontalAdvance(text(m.name));
            if (q.y() > in.center().y() && q.x() + w + 14 < in.right()) p.drawText(q + QPointF(10, line / 3.), text(m.name));
            else middle(q + QPointF(0, -10), text(m.name));
        }
        p.setClipping(false);
        p.setPen(frame), p.drawRect(in);
        for (int t = int(std::ceil(c.low.first / 20)) * 20; t <= c.high.first; t += 20) {
            const QString s = QString::number(t);
            p.drawText(QPointF(at({t, c.low.second}).x() - fontMetrics().horizontalAdvance(s) / 2., in.bottom() + line), s);
        }
        for (int e = int(std::ceil(c.low.second)); e <= c.high.second; ++e) {
            const QString s = QLocale(QLocale::English).toString(std::pow(10., e), 'g', 6);
            const double y = at({c.low.first, e}).y();
            p.drawLine(QPointF(in.left(), y), QPointF(in.left() + 5, y)), p.drawText(QPointF(in.left() - 6 - fontMetrics().horizontalAdvance(s), y + line / 3.), s);
        }
        p.drawText(QPointF(in.center().x() - fontMetrics().horizontalAdvance(text(c.across)) / 2., in.bottom() + 2.2 * line), text(c.across));
        p.drawText(QPointF(4, line - 2), text(c.up));
    }
};

class PanelView : public QWidget {
  public:
    PanelView(const PanelSource& source, std::function<QString()> address) : source(source), address(std::move(address)) {
        auto* all = new QVBoxLayout(this);
        QFont large = font();
        large.setPointSizeF(1.4 * large.pointSizeF()), large.setBold(true);
        title.setFont(large);
        for (auto* l : {&title, &words, &where, &note}) {
            l->setWordWrap(true), l->setTextInteractionFlags(Qt::TextSelectableByMouse), all->addWidget(l);
            if (l == &where) all->addLayout(&rows), all->addWidget(&chart, 1);
        }
        title.setObjectName(text(source.id) + "Title");
        where.setToolTip("Where the camera is. goto brings it back here.");
        ask.setInterval(250);
        ask.callOnTimeout([this] { look(); });
    }

  protected:
    void showEvent(QShowEvent*) override { look(), ask.start(); }
    void hideEvent(QHideEvent*) override { ask.stop(); }

  private:
    const PanelSource& source;
    std::function<QString()> address;
    QLabel title, words, where, note;
    QGridLayout rows;
    ChartView chart;
    QTimer ask;
    std::optional<QString> asked; // what the panel on its way or on show is about
    std::future<Panel> coming;

    void look() {
        if (coming.valid()) {
            if (coming.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            show(coming.get());
        }
        const QString now = address ? address() : QString();
        if (asked == now) return;
        asked = now;
        parametric::PanelPlace place;
        if (const auto at = Place::read(now.toStdString())) place = {at->body, at->latitude, at->longitude, at->height};
        coming = std::async(std::launch::async, [&source = source, place] { return source.at(place); });
        QTimer::singleShot(30, this, [this] { look(); }); // soon, and not only at the next tick
    }
    void show(const Panel& panel) {
        title.setText(text(panel.title)), title.setVisible(!panel.title.empty()), words.setText(text(panel.words)), words.setVisible(!panel.words.empty());
        where.setText(asked.value_or(QString())), note.setText(text(panel.note));
        while (auto* item = rows.takeAt(0)) delete item->widget(), delete item;
        for (int k = 0; k < int(panel.rows.size()); ++k) {
            const auto& r = panel.rows[size_t(k)];
            auto *name = new QLabel(text(r.name)), *value = new QLabel(text(r.value)), *from = new QLabel(text(r.from));
            QFont bold = font(), small = font();
            bold.setBold(true), value->setFont(bold), small.setPointSizeF(.8 * small.pointSizeF()), from->setFont(small);
            from->setForegroundRole(QPalette::PlaceholderText);
            int column = 0;
            for (auto* l : {name, value, from}) l->setWordWrap(true), l->setAlignment(Qt::AlignTop), rows.addWidget(l, k, column++);
            value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        }
        rows.setColumnStretch(0, 2), rows.setColumnStretch(1, 5), rows.setColumnStretch(2, 2);
        chart.chart = panel.chart, chart.setVisible(bool(panel.chart)), chart.update();
    }
};

} // namespace

void addPanels(QMainWindow* window, QMenu* menu, std::function<QString()> address) {
    for (const auto& source : parametric::panels()) {
        auto* dock = new QDockWidget(text(source.name), window);
        dock->setObjectName(text(source.id) + "Dock");
        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true), scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(new PanelView(source, address));
        dock->setWidget(scroll);
        window->addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->hide();
        menu->addAction(dock->toggleViewAction());
    }
}
