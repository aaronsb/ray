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
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

using parametric::Panel;
using parametric::PanelSource;

namespace {

QString text(const std::string& s) { return QString::fromStdString(s); }

class ChartView : public QWidget {
  public:
    // Paints anew only if something has moved by half a pixel or has another name.
    void set(const std::optional<Panel::Chart>& next) {
        setVisible(bool(next));
        if (chart && next && looksLike(*next)) return;
        chart = next, update();
    }
    ChartView() { setMinimumSize(300, 260), setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }

  private:
    std::optional<Panel::Chart> chart; // as it was painted last
    bool looksLike(const Panel::Chart& b) const {
        const auto& a = *chart;
        const auto near = [&](const Panel::Point& p, const Panel::Point& q) {
            return std::abs(p.first - q.first) * width() < .5 * std::abs(a.high.first - a.low.first) && std::abs(p.second - q.second) * height() < .5 * std::abs(a.high.second - a.low.second);
        };
        const auto along = [&](const std::vector<Panel::Point>& p, const std::vector<Panel::Point>& q) { return std::equal(p.begin(), p.end(), q.begin(), q.end(), near); };
        return a.across == b.across && a.up == b.up && a.low == b.low && a.high == b.high &&
               std::equal(a.areas.begin(), a.areas.end(), b.areas.begin(), b.areas.end(), [&](const auto& p, const auto& q) { return p.name == q.name && p.color == q.color && near(p.label, q.label) && along(p.edge, q.edge); }) &&
               std::equal(a.lines.begin(), a.lines.end(), b.lines.begin(), b.lines.end(), [&](const auto& p, const auto& q) { return p.name == q.name && p.color == q.color && p.arrow == q.arrow && along(p.points, q.points); }) &&
               std::equal(a.marks.begin(), a.marks.end(), b.marks.begin(), b.marks.end(), [&](const auto& p, const auto& q) { return p.name == q.name && p.color == q.color && near(p.at, q.at); });
    }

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
        // Beside the point or above it, wherever the name fits and meets no other.
        std::vector<QRectF> taken;
        for (const auto& m : c.marks) {
            const QPointF q = at(m.at);
            const QString name = text(m.name);
            const double w = fontMetrics().horizontalAdvance(name), h = line;
            const QRectF right(q.x() + 10, q.y() - h / 2, w, h), left(q.x() - 10 - w, q.y() - h / 2, w, h), above(q.x() - w / 2, q.y() - 8 - h, w, h), below(q.x() - 12, q.y() + 8, w, h);
            const bool low = q.y() > in.center().y();
            QRectF spot = low ? below : above;
            for (const auto& r : low ? std::array{right, below, left, above} : std::array{above, below, right, left})
                if (in.contains(r) && std::none_of(taken.begin(), taken.end(), [&](const QRectF& t) { return t.intersects(r); })) { spot = r; break; }
            taken.push_back(spot);
            p.setPen(Qt::NoPen), p.setBrush(QColor(QRgb(m.color))), p.drawEllipse(q, 5, 5);
            p.setBrush(Qt::NoBrush), p.setPen(QColor(QRgb(m.color))), p.drawText(spot, Qt::AlignCenter | Qt::TextDontClip, name);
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
    void hideEvent(QHideEvent*) override { ask.stop(), coming.reset(), asked.reset(); }

  private:
    const PanelSource& source;
    std::function<QString()> address;
    QLabel title, words, where, note;
    QGridLayout rows;
    std::vector<std::array<QLabel*, 2>> labels; // name and value of each row
    ChartView chart;
    QTimer ask;
    std::optional<QString> asked; // what the panel on its way or on show is about
    // An answer on its way. Whoever lets go of it never sees it, so one that
    // comes late cannot take the place of what one looks at by then.
    struct Answer {
        QString address, subject;
        std::mutex lock;
        std::optional<Panel> panel;
    };
    std::shared_ptr<Answer> coming;
    // What a place is about: the name before its numbers. Within one planet an
    // answer for a place just left is still welcome.
    static QString subjectOf(const QString& address) { return address.section('@', 0, 0); }
    QString here() const { return address ? address() : QString(); }

    void fetch(const QString& now) {
        if (coming && coming->subject != subjectOf(now)) coming.reset(), asked.reset();
        if (!coming) return;
        std::optional<Panel> panel;
        if (std::lock_guard hold(coming->lock); true) panel.swap(coming->panel);
        if (panel) show(*panel, std::exchange(coming, nullptr)->address);
    }
    void look() {
        const QString now = here();
        fetch(now);
        if (coming || asked == now) return;
        asked = now;
        parametric::PanelPlace place;
        if (const auto at = Place::read(now.toStdString())) place = {at->body, at->latitude, at->longitude, at->height};
        coming = std::make_shared<Answer>();
        coming->address = now, coming->subject = subjectOf(now);
        QThreadPool::globalInstance()->start([answer = coming, &source = source, place] {
            Panel panel;
            try {
                panel = source.at(place);
            } catch (const std::exception& e) {
                panel.note = source.name + " could not answer: " + e.what();
            }
            std::lock_guard hold(answer->lock);
            answer->panel = std::move(panel);
        });
        QTimer::singleShot(30, this, [this] { fetch(here()); }); // soon, and not only at the next tick. A new question waits for that, or a moving camera would bring one every 30 ms
    }
    void show(const Panel& panel, const QString& about) {
        title.setText(text(panel.title)), title.setVisible(!panel.title.empty()), words.setText(text(panel.words)), words.setVisible(!panel.words.empty());
        where.setText(about), note.setText(text(panel.note));
        // A label lays the whole panel out anew when its text changes, and does nothing when it stays.
        while (labels.size() > panel.rows.size()) {
            for (auto* l : labels.back()) delete l;
            labels.pop_back();
        }
        while (labels.size() < panel.rows.size()) {
            const std::array both{new QLabel, new QLabel};
            both[1]->setTextFormat(Qt::RichText), both[1]->setTextInteractionFlags(Qt::TextSelectableByMouse);
            for (int k : {0, 1}) both[k]->setWordWrap(true), both[k]->setAlignment(Qt::AlignTop), rows.addWidget(both[k], int(labels.size()), k);
            labels.push_back(both);
        }
        for (size_t k = 0; k < labels.size(); ++k) {
            const auto& r = panel.rows[k];
            labels[k][0]->setText(text(r.name));
            labels[k][1]->setText("<b>" + text(r.value).toHtmlEscaped() + "</b> <small>" + text(r.from).toHtmlEscaped() + "</small>");
        }
        rows.setColumnStretch(0, 1), rows.setColumnStretch(1, 4);
        chart.set(panel.chart);
    }
};

} // namespace

void addPanels(QMainWindow* window, QMenu* menu, std::function<QString()> address) {
    for (const auto& source : parametric::panels()) {
        auto* dock = new QDockWidget(text(source.name), window);
        dock->setObjectName(text(source.id) + "Dock");
        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true), scroll->setFrameShape(QFrame::NoFrame), scroll->setMinimumWidth(360);
        scroll->setWidget(new PanelView(source, address));
        dock->setWidget(scroll);
        window->addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->hide();
        menu->addAction(dock->toggleViewAction());
    }
}
