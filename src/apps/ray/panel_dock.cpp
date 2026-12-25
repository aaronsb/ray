#include "panel_dock.h"
#include "frame_log.h"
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
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

using parametric::Panel;
using parametric::PanelSource;

namespace {

// A panel can come from elsewhere, and laying out a page without end would hold up the window.
constexpr size_t mostRows = 200;
constexpr int mostLetters = 2000;
QString text(const std::string& s) {
    const QString out = QString::fromUtf8(s.data(), std::min<qsizetype>(s.size(), 4 * mostLetters));
    return out.size() > mostLetters ? out.left(mostLetters) + QChar(0x2026) : out;
}

// At most eight round numbers from one end of an axis to the other.
std::vector<double> ticksOf(double low, double high, bool whole = false) {
    const double most = (high - low) / 7, ten = std::pow(10., std::floor(std::log10(most)));
    double step = most <= ten ? ten : most <= 2 * ten ? 2 * ten : most <= 5 * ten ? 5 * ten : 10 * ten;
    if (whole) step = std::max(1., step);
    std::vector<double> out;
    for (int k = 0; k < 9; ++k)
        if (const double t = (std::ceil(low / step) + k) * step; t <= high) out.push_back(t);
    return out;
}
// Whether a chart from somebody else can be drawn at all.
bool drawable(const Panel::Chart& c) {
    const auto good = [](const Panel::Point& p) { return std::isfinite(p.first) && std::isfinite(p.second) && std::abs(p.first) < 1e12 && std::abs(p.second) < 1e12; };
    size_t points = 0;
    const auto all = [&](const std::vector<Panel::Point>& line) { return points += line.size(), points <= 200000 && std::all_of(line.begin(), line.end(), good); };
    return good(c.low) && good(c.high) && c.high.first - c.low.first > 1e-9 && c.high.second - c.low.second > 1e-9 && c.marks.size() <= 1000 && c.areas.size() + c.lines.size() <= 200 &&
           std::all_of(c.areas.begin(), c.areas.end(), [&](const auto& a) { return good(a.label) && all(a.edge); }) &&
           std::all_of(c.lines.begin(), c.lines.end(), [&](const auto& l) { return all(l.points); }) && std::all_of(c.marks.begin(), c.marks.end(), [&](const auto& m) { return good(m.at); });
}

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
        for (const double t : ticksOf(c.low.first, c.high.first)) {
            const QString s = QString::number(t);
            p.drawText(QPointF(at({t, c.low.second}).x() - fontMetrics().horizontalAdvance(s) / 2., in.bottom() + line), s);
        }
        for (const double e : ticksOf(c.low.second, c.high.second, true)) {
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
    PanelView(const PanelSource& source, std::shared_ptr<QThreadPool> threads, std::function<QString()> address, std::function<QString(const QString&)> chosen)
        : source(source), threads(std::move(threads)), address(std::move(address)), chosen(std::move(chosen)) {
        auto* all = new QVBoxLayout(this);
        QFont large = font();
        large.setPointSizeF(1.4 * large.pointSizeF()), large.setBold(true);
        title.setFont(large);
        for (auto* l : {&title, &words, &where, &note}) {
            // Plain, or text from elsewhere could be HTML and load a picture.
            l->setTextFormat(Qt::PlainText), l->setWordWrap(true), l->setTextInteractionFlags(Qt::TextSelectableByMouse), all->addWidget(l);
            if (l == &where) all->addLayout(&rows), all->addWidget(&chart, 1);
        }
        title.setObjectName(text(source.id) + "Title");
        where.setToolTip("Where the camera is. goto brings it back here.");
        ask.setInterval(250);
        ask.callOnTimeout([this] { look(); });
    }
    ~PanelView() override { drop(); }

  protected:
    void showEvent(QShowEvent*) override { look(), ask.start(); }
    void hideEvent(QHideEvent*) override { ask.stop(), drop(); }

  private:
    const PanelSource& source;
    std::shared_ptr<QThreadPool> threads;
    std::function<QString()> address;
    std::function<QString(const QString&)> chosen;
    QLabel title, words, where, note;
    QGridLayout rows;
    std::vector<std::array<QLabel*, 2>> labels; // name and value of each row
    ChartView chart;
    QTimer ask;
    struct Question { QString address, chosen; bool operator==(const Question& o) const { return address == o.address && chosen == o.chosen; } };
    QString shown; // the address of what is on show
    std::optional<Question> asked; // what the panel on its way or on show is about
    // An answer on its way. Whoever lets go of it never sees it, so one that
    // comes late cannot take the place of what one looks at by then.
    struct Answer {
        Question about;
        std::shared_ptr<std::atomic<bool>> dropped = std::make_shared<std::atomic<bool>>(false);
        std::mutex lock;
        std::optional<Panel> panel;
    };
    std::shared_ptr<Answer> coming;
    // An answer for a place just left on the same planet is still welcome. One
    // for another planet, or for something else that was chosen, is not. No
    // address means no place right now, as during an export, and says nothing.
    static bool alike(const Question& a, const Question& now) { return a.chosen == now.chosen && (now.address.isEmpty() || a.address.section('@', 0, 0) == now.address.section('@', 0, 0)); }
    Question now() const { return {address ? address() : QString(), chosen ? chosen(text(source.id)) : QString()}; }

    void drop() {
        if (coming) *coming->dropped = true;
        coming.reset(), asked.reset();
    }
    void fetch(const Question& about) {
        if (coming && !alike(coming->about, about)) drop();
        if (!coming) return;
        std::optional<Panel> panel;
        if (std::lock_guard hold(coming->lock); true) panel.swap(coming->panel);
        if (panel) show(*panel, std::exchange(coming, nullptr)->about.address);
    }
    void look() {
        const Question about = now();
        fetch(about);
        const bool away = about.address.isEmpty();
        where.setText(!away ? shown : shown.isEmpty() ? "No place to show right now." : "No place right now. The last one was " + shown);
        if (away || coming || asked == about) return;
        asked = about, coming = std::make_shared<Answer>(), coming->about = about;
        parametric::PanelPlace place;
        if (const auto at = Place::read(about.address.toStdString())) place = {at->body, at->latitude, at->longitude, at->height};
        place.chosen = about.chosen.toStdString(), place.dropped = coming->dropped;
        threads->start([answer = coming, &source = source, place] {
            [[maybe_unused]] static thread_local const bool named = (nameThread("ray panels"), true);
            if (!place.wanted()) return; // one that waited for a thread in vain
            Panel panel;
            try {
                panel = source.at(place);
            } catch (const std::exception& e) {
                panel = {}, panel.note = source.name + " could not answer: " + e.what();
            } catch (...) {
                panel = {}, panel.note = source.name + " could not answer.";
            }
            std::lock_guard hold(answer->lock);
            answer->panel = std::move(panel);
        });
        QTimer::singleShot(30, this, [this] { fetch(now()); }); // soon, and not only at the next tick. A new question waits for that, or a moving camera would bring one every 30 ms
    }
    void show(const Panel& panel, const QString& about) {
        title.setText(text(panel.title)), title.setVisible(!panel.title.empty()), words.setText(text(panel.words)), words.setVisible(!panel.words.empty());
        shown = about, where.setText(about);
        const bool drawn = !panel.chart || drawable(*panel.chart);
        note.setText(text(panel.note) + (drawn ? QString() : QString("\nThe chart holds numbers that cannot be drawn, or too many parts.")));
        const size_t shown = std::min(panel.rows.size(), mostRows), left = panel.rows.size() - shown, all = shown + (left ? 1 : 0); // and a line for those left out
        // A label lays the whole panel out anew when its text changes, and does nothing when it stays.
        while (labels.size() > all) {
            for (auto* l : labels.back()) delete l;
            labels.pop_back();
        }
        while (labels.size() < all) {
            const std::array both{new QLabel, new QLabel};
            both[0]->setTextFormat(Qt::PlainText), both[1]->setTextFormat(Qt::RichText), both[1]->setTextInteractionFlags(Qt::TextSelectableByMouse);
            for (int k : {0, 1}) both[k]->setWordWrap(true), both[k]->setAlignment(Qt::AlignTop), rows.addWidget(both[k], int(labels.size()), k);
            labels.push_back(both);
        }
        for (size_t k = 0; k < shown; ++k) {
            const auto& r = panel.rows[k];
            labels[k][0]->setText(text(r.name));
            labels[k][1]->setText("<b>" + text(r.value).toHtmlEscaped() + "</b> <small>" + text(r.from).toHtmlEscaped() + "</small>");
        }
        if (left) labels[shown][0]->setText(QString(QChar(0x2026))), labels[shown][1]->setText(QLocale(QLocale::English).toString(qulonglong(left)) + (left == 1 ? " more row is left out" : " more rows are left out"));
        rows.setColumnStretch(0, 1), rows.setColumnStretch(1, 4);
        chart.set(drawn ? panel.chart : std::nullopt);
    }
};

} // namespace

void addPanels(QMainWindow* window, QMenu* menu, std::function<QString()> address, std::function<QString(const QString&)> chosen) {
    // Two, so that a new choice need not wait for an old one, and no more, so
    // that many choices do not take the processor from the picture.
    const auto threads = std::make_shared<QThreadPool>();
    threads->setMaxThreadCount(2);
    for (const auto& source : parametric::panels()) {
        auto* dock = new QDockWidget(text(source.name), window);
        dock->setObjectName(text(source.id) + "Dock");
        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true), scroll->setFrameShape(QFrame::NoFrame), scroll->setMinimumWidth(360);
        scroll->setWidget(new PanelView(source, threads, address, chosen));
        dock->setWidget(scroll);
        window->addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->hide();
        menu->addAction(dock->toggleViewAction());
    }
}
