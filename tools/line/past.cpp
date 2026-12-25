#include "past.h"
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>
#include <climits>

namespace {
constexpr int most = 500;                        // entries and notes
constexpr int row = 26, small = 17, under = 20;  // pixels of the figure from one line to the next
constexpr int sign = 14, words = 32, name = 54;  // where signs, words, and the words behind the name of a pane begin
const QMap<QString, QString> paints{{"red", "#ff4646"}, {"green", "#46ff46"}, {"blue", "#4646ff"}};

QStringList wrapped(const QString& text, int letters) {
    QStringList out;
    for (auto line : text.split('\n')) {
        while (line.size() > letters && letters > 4) {
            auto cut = line.lastIndexOf(' ', letters);
            if (cut < letters / 2) cut = letters;
            out << line.left(cut);
            line = line.mid(cut).trimmed();
        }
        out << line;
    }
    return out;
}
} // namespace

Past::Past(const Look& look) : look(look) {
    setFrameShape(QFrame::NoFrame), setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    resized();
    viewport()->setMouseTracking(true);
}

void Past::resized() { setFont(letters::font(look.small, look.scale)), setMinimumHeight(lines(2)), arrange(); }

double Past::unit() const { return letters::unit(look.small, look.scale); }
std::pair<int, int> Past::begins() const { return {u(sign) - fontMetrics().horizontalAdvance('m') / 2, u(words)}; }
int Past::room() const { return viewport()->width() - u(words) - u(8); }

bool Past::shows(const Item& i) const {
    if (i.entry.isEmpty()) return amount != "quiet" || !i.picture.isNull();
    if (i.entry.contains("refused") || i.entry["by"].toString().isEmpty()) return true;
    return amount == "all" || (amount == "summary" && !i.entry["view"].toBool());
}

void Past::showing(const QString& to) {
    if (std::exchange(amount, to.isEmpty() ? "summary" : to) != amount) arrange();
}

void Past::entry(const QJsonObject& e) {
    auto it = std::find_if(items.rbegin(), items.rend(), [&](const Item& i) { return i.entry["id"] == e["id"] && !i.entry.isEmpty(); });
    const bool fresh = it == items.rend();
    if (fresh) items.push_back({}), it = items.rbegin();
    if (e["open"].toBool() && !it->entry["open"].toBool()) it->open = true;
    it->entry = e;
    const bool last = it == items.rbegin();
    if (items.size() > most) items.erase(items.begin());
    // Who types wants to see what comes of it. What a pane does tears nobody away who reads above.
    if (fresh && shows(items.back())) holds = false, follows |= e["by"].toString().isEmpty();
    arrange();
    if (last && follows && shows(items.back())) reveal(items.back()), holds = items.back().bottom - items.back().top > viewport()->height();
}

int Past::note(const QString& text) {
    items.push_back({{}, text, {}, false, false});
    arrange();
    return int(items.size()) - 1;
}
void Past::picture(int place, const QImage& of) {
    if (place >= int(items.size())) return;
    items[place].note.clear(), items[place].picture = of;
    arrange();
}

// Everything gets its place here, and painting only looks it up.
void Past::arrange() {
    auto* bar = verticalScrollBar();
    const QFontMetrics metrics(font());
    const int cell = std::max(1, metrics.horizontalAdvance('m')), right = viewport()->width() - u(8);
    const QColor ink(look.ink), thin(look.thin), faint(look.faint), accent(look.accent);
    pieces.clear(), spots.clear();
    int y = u(4), item = 0;
    const auto put = [&](int x, int middle, const QString& text, const QColor& color) {
        const QRect at(x, middle - metrics.height() / 2, metrics.horizontalAdvance(text) + 1, metrics.height());
        pieces.push_back({Piece::Words, at, text, color, false, item});
        return at.right();
    };
    const auto rule = [&](int x0, int y0, int x1, int y1) { pieces.push_back({Piece::Line, QRect(QPoint(x0, y0), QPoint(x1, y1)), {}, faint, false, item}); };
    const auto caret = [&](int x, int middle, bool open) { pieces.push_back({Piece::Caret, QRect(x - u(9), middle - u(9), 2 * u(9) + 1, 2 * u(9) + 1), {}, ink, open, item}); };
    // Text over as many lines as it needs. Returns the height below the first.
    const auto text = [&](int x, int middle, const QString& said, const QColor& color, int step) {
        int down = 0;
        for (const auto& line : wrapped(said, std::max(10, (right - x) / cell))) put(x, middle + down, line, color), down += u(step);
        return down - u(step);
    };
    const auto details = [&](const Item& i, int x, int top) {
        const auto d = i.entry["details"].toObject();
        int at = top;
        if (d.contains("text")) at += text(x, at, d["text"].toString(), d.contains("rows") ? thin : ink, small) + u(small);
        if (d.contains("rows")) {
            const auto heads = d["columns"].toVariant().toStringList();
            const auto rows = d["rows"].toArray(), clicks = d["clicks"].toArray();
            const int first = d["first"].toInt(int(rows.size())), all = int(rows.size()), count = i.rest ? all : first;
            std::vector<int> wide;
            for (const auto& h : heads) wide.push_back(int(h.size()));
            for (int k = 0; k < count; ++k)
                for (int c = 0; c < int(wide.size()); ++c) wide[c] = std::max(wide[c], int(rows[k].toArray()[c].toString().size()) + (paints.contains(rows[k].toArray()[c].toString()) ? 2 : 0));
            if (count) {
                int total = x;
                std::vector<int> begin, most;
                for (const int w : wide) { // the last column has what is left
                    most.push_back(begin.size() + 1 < wide.size() ? 40 : std::max(40, (right - total) / cell - 1));
                    begin.push_back(total), total += (std::min(w, most.back()) + 3) * cell;
                }
                for (int c = 0; c < int(heads.size()); ++c) put(begin[c], at, heads[c], thin);
                rule(x, at + u(9), std::min(total, right), at + u(9));
                at += u(small + 3);
                for (int k = 0; k < count; ++k, at += u(small)) {
                    if (k < clicks.size()) spots.push_back({QRect(x - cell, at - u(small) / 2, std::min(total, right) - x, u(small)), item, 3, clicks[k].toString()});
                    for (int c = 0; c < int(heads.size()); ++c) {
                        const auto cell_ = rows[k].toArray()[c].toString();
                        const bool paint = paints.contains(cell_);
                        if (paint) pieces.push_back({Piece::Swatch, QRect(begin[c], at - u(4), u(8), u(8)), {}, QColor(paints[cell_]), false, item});
                        put(begin[c] + (paint ? 2 * cell + cell / 2 : 0), at, cell_.size() > most[c] ? cell_.left(most[c] - 2) + ".." : cell_, ink);
                    }
                }
            }
            if (first < all) {
                at += u(4);
                caret(x + u(9), at, i.rest);
                const int bodies = d["bodies"].toInt();
                put(x + u(28), at, i.rest ? "fewer" : QString("%1 more%2").arg(all - first).arg(bodies ? QString(", of %1 %2").arg(bodies).arg(bodies == 1 ? "body" : "bodies") : QString()), thin);
                spots.push_back({QRect(x, at - u(row / 2), right - x, u(row)), item, 1, {}});
                at += u(row);
            }
        }
        for (const auto& c : d["commands"].toArray()) {
            const auto command = c.toString();
            const int x1 = put(x, at, command.size() * cell > right - x - 8 * cell ? command.left((right - x) / cell - 11) + ".." : command, thin) + 2 * cell;
            const int x2 = put(x1, at, "copy", ink);
            rule(x1, at + u(8), x2, at + u(8));
            spots.push_back({QRect(x1 - cell, at - u(9), x2 - x1 + 2 * cell, u(18)), item, 2, command});
            at += u(small);
        }
        return at;
    };
    for (; item < int(items.size()); ++item) {
        auto& i = items[item];
        i.top = i.bottom = y;
        if (!shows(i)) continue;
        if (i.entry.isEmpty()) {
            if (!i.picture.isNull()) {
                const auto size = i.picture.deviceIndependentSize().toSize();
                pieces.push_back({Piece::Picture, QRect(QPoint(u(words), y), size), {}, {}, false, item});
                y += size.height() + u(8);
            } else y += text(u(words), y + u(small / 2), i.note, thin, small) + u(small + 4);
            continue;
        }
        const auto& e = i.entry;
        const auto by = e["by"].toString();
        const bool more = e.contains("details"), typed = by.isEmpty();
        const QColor said = i.open ? ink : thin;
        int middle = y + u(row / 2), left = 0; // left: the middle of the caret
        const int top = y;
        if (typed) {
            put(u(sign) - cell / 2, middle, ">", resting ? thin : accent);
            middle += text(u(words), middle, e[e.contains("typed") ? "typed" : "command"].toString(), ink, small) + u(more ? row : under);
        }
        if (e.contains("refused")) middle += text(typed ? u(words) : u(words + name), middle, e["refused"].toString(), accent, small) + u(under);
        else if (e.contains("summary") || more || !typed) {
            int x = u(words);
            if (typed && more) left = u(words + 9), x = u(words + 28);
            if (!typed) {
                if (more) left = u(sign);
                x = std::max(u(words + name), put(u(words), middle, by, thin) + 2 * cell);
            }
            const auto summary = e["summary"].toString() + (e.contains("more") && !i.open ? QString("   %1 more").arg(e["more"].toInt()) : QString());
            if (more) caret(left, middle, i.open), spots.push_back({QRect(0, (typed ? middle - u(row / 2) : top), viewport()->width(), u(row)), item, 0, {}});
            const int line = middle;
            middle += text(x, middle, summary, said, small) + u(more ? row : under);
            if (i.open && more) {
                const int bottom = details(i, x, middle);
                rule(left, line + u(12), left, bottom - u(small));
                middle = bottom + u(6);
            }
        }
        for (const auto& n : e["notes"].toArray()) middle += text(u(typed ? words : words + name), middle, n.toString(), thin, small) + u(small);
        i.bottom = y = std::max(top + u(row), middle - u(row / 2));
    }
    tall = y + u(4);
    bar->setPageStep(viewport()->height()), bar->setSingleStep(u(small));
    own = true;
    bar->setRange(0, std::max(0, tall - viewport()->height()));
    own = false;
    if (follows && !holds) to(bar->maximum());
    viewport()->update();
    if (tell) tell(this->text());
}

QString Past::text() const {
    QStringList all;
    int last = INT_MIN;
    auto sorted = pieces; // rows from the top, each from the left
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return std::pair(a.at.center().y(), a.at.x()) < std::pair(b.at.center().y(), b.at.x()); });
    for (const auto& p : sorted) {
        if (p.kind != Piece::Words && p.kind != Piece::Caret) continue;
        const auto word = p.kind == Piece::Caret ? QString(p.open ? "[v]" : "[>]") : p.text;
        if (p.at.center().y() != last) all << word, last = p.at.center().y();
        else all.last() += " " + word;
    }
    return all.join('\n');
}

QRect Past::find(const QString& word, int which) const {
    for (const auto& p : pieces)
        if (p.kind == Piece::Words && p.text.startsWith(word) && !which--) return p.at;
    return {};
}

void Past::paintEvent(QPaintEvent* event) {
    QPainter painter(viewport());
    painter.fillRect(event->rect(), QColor(look.page));
    painter.translate(0, -verticalScrollBar()->value());
    const auto seen = event->rect().translated(0, verticalScrollBar()->value());
    painter.setFont(font());
    if (hover >= 0 && hover < int(spots.size()) && spots[hover].what != 2) {
        auto back = QColor(look.faint);
        back.setAlpha(70), painter.fillRect(spots[hover].at, back);
    }
    for (const auto& p : pieces) {
        if (!p.at.adjusted(-2, -2, 2, 2).intersects(seen)) continue;
        painter.setPen(p.color);
        switch (p.kind) {
        case Piece::Words: painter.drawText(p.at, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, p.text); break;
        case Piece::Line: painter.drawLine(p.at.topLeft(), p.at.bottomRight()); break;
        case Piece::Swatch: painter.fillRect(p.at, p.color); break;
        case Piece::Picture: painter.drawImage(p.at.topLeft(), items[p.item].picture); break;
        case Piece::Caret: {
            painter.fillRect(p.at, QColor(look.page));
            painter.setPen(QColor(look.faint)), painter.drawRect(p.at.adjusted(0, 0, -1, -1));
            const auto c = p.at.center();
            for (int k = 0, n = u(5); k <= n; ++k) {
                painter.setPen(p.color);
                if (p.open) painter.drawLine(c.x() - n + k, c.y() - n / 2 + k, c.x() + n - k, c.y() - n / 2 + k);
                else painter.drawLine(c.x() - n / 2 + k, c.y() - n + k, c.x() - n / 2 + k, c.y() + n - k);
            }
        }
        }
    }
}

const Past::Spot* Past::spot(const QPoint& at) const {
    const auto p = at + QPoint(0, verticalScrollBar()->value());
    for (auto it = spots.rbegin(); it != spots.rend(); ++it) // what lies inside of an entry comes later
        if (it->at.contains(p)) return &*it;
    return nullptr;
}
void Past::mouseMoveEvent(QMouseEvent* e) {
    const auto* s = spot(e->position().toPoint());
    if (std::exchange(hover, s ? int(s - spots.data()) : -1) == hover) return;
    viewport()->setCursor(s ? Qt::PointingHandCursor : Qt::ArrowCursor), viewport()->update();
}
void Past::mouseReleaseEvent(QMouseEvent* e) {
    const auto* s = e->button() == Qt::LeftButton ? spot(e->position().toPoint()) : nullptr;
    if (!s) return;
    if (s->what == 2) return copy ? copy(s->text) : void();
    if (s->what == 3) return send ? send(QString(s->text)) : void(); // a copy, since an answer moves the rows
    auto& i = items[s->item];
    const bool rest = s->what;
    (rest ? i.rest : i.open) ^= true;
    follows = false; // the row under the hand stays where it is
    arrange();
    if (rest ? i.rest : i.open) reveal(i);
    follows = verticalScrollBar()->value() >= verticalScrollBar()->maximum() - u(row);
}
void Past::to(int value) {
    own = true, verticalScrollBar()->setValue(value), own = false;
}
void Past::scrollContentsBy(int, int) {
    if (!own) follows = verticalScrollBar()->value() >= verticalScrollBar()->maximum() - u(row), holds = false;
    viewport()->update();
}
void Past::reveal(const Item& i) {
    to(std::min(i.top, std::max(verticalScrollBar()->value(), i.bottom + u(4) - viewport()->height())));
}
