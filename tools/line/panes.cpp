#include "panes.h"
#include "ball.h"
#include "card.h"
#include "entry.h"
#include "past.h"
#include "figure.h"
#include "known.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QHeaderView>
#include <QHelpEvent>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QToolTip>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

// ---- The connection

bool Link::open(const QString& path) {
    socket.connectToServer(path);
    if (!socket.waitForConnected(5000)) return false;
    // The first line says all there is. It stays, and the panes hear it later.
    while (!socket.canReadLine() && socket.waitForReadyRead(5000)) {}
    first = QJsonDocument::fromJson(socket.peek(socket.bytesAvailable()).split('\n')[0]).object()["now"].toObject();
    QObject::connect(&socket, &QLocalSocket::readyRead, &socket, [this] { hear(); });
    QObject::connect(&socket, &QLocalSocket::disconnected, qApp, &QCoreApplication::quit);
    send("hello navigator");
    return true;
}

namespace {
QString written(const QJsonObject& entry) { return entry[entry.contains("typed") ? "typed" : "command"].toString(); }
}
void Link::hear() {
    while (socket.canReadLine()) {
        const auto o = QJsonDocument::fromJson(socket.readLine()).object();
        if (o.contains("now")) {
            now = o["now"].toObject();
            for (const auto& e : now["entries"].toArray())
                if (e.toObject()["by"].toString().isEmpty()) history << written(e.toObject());
        }
        if (const auto key = o["changed"].toString(); !key.isEmpty()) now[key] = o["to"];
        if (o.contains("prompt")) now["prompt"] = o["prompt"], now["asks"] = o["asks"], now["options"] = o["options"];
        // What the arrow up brings back is what somebody typed.
        if (const auto e = o["entry"].toObject(); !e.isEmpty() && !e["done"].toBool() && e["by"].toString().isEmpty()) history << written(e);
        for (const auto& listener : listeners) listener(o);
    }
}

void Link::menu(QMenu& menu, const QString& id) {
    const auto word = [this](QMenu* in, const QString& label, const QString& text) { in->addAction(label, [this, text] { send(text, text.isEmpty() ? "" : "system"); }); };
    const auto no = [&](const QString& text) { menu.addAction(text)->setEnabled(false); };
    if (!history.isEmpty()) word(&menu, "Repeat: " + history.last(), "");
    menu.addSection(id);
    const auto places = now["worlds"].toObject()[id].toArray();
    if (places.isEmpty()) no("Go there: Ray cannot show it");
    else {
        auto* there = menu.addMenu("Go there");
        for (const auto& p : places) word(there, p.toString() == "home" ? "where the scene starts" : p.toString(), "go " + id + " " + p.toString());
    }
    word(&menu, "Snapshot", "snapshot " + id);
    menu.addAction("State a value", [this, id] { send("state " + id, "system"); if (typing) typing(); });
    word(&menu, "Why a value", "why " + id);
    no("Standpoint map: not made for a generated body yet");
    menu.addAction("Copy its data", [this, id] {
        for (const auto& b : now["bodies"].toArray())
            if (b.toObject()["id"] == id) QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(b.toObject()).toJson(QJsonDocument::Compact)));
    });
}

// ---- What is gray in a pane that is not the active one

void rest(QWidget* w, bool is) { w->setProperty("rest", is), restyle(w); }

QPixmap rested(const QPixmap& picture, const QJsonArray& where, const Look& look) {
    auto image = picture.toImage().convertToFormat(QImage::Format_RGB32);
    const QColor page(look.page), accent(look.accent), thin(look.thin);
    const auto mixed = [&](const QColor& to, double part) { return qRgb(int(std::lround(page.red() + part * (to.red() - page.red()))), int(std::lround(page.green() + part * (to.green() - page.green()))), int(std::lround(page.blue() + part * (to.blue() - page.blue())))); };
    for (const auto& w : where) {
        const auto box = w.toArray();
        const auto at = QRect(QPoint(box[0].toInt(), box[1].toInt()), QPoint(box[2].toInt(), box[3].toInt())) & image.rect();
        for (int y = at.top(); y <= at.bottom(); ++y)
            for (auto* p = reinterpret_cast<QRgb*>(image.scanLine(y)) + at.left(), *end = p + at.width(); p < end; ++p) {
                // The edges of a line on the light page are mixed with it.
                const double part = std::clamp(double(qRed(*p) - page.red()) / (accent.red() - page.red()), 0., 1.), green = std::clamp(double(qGreen(*p) - page.green()) / (accent.green() - page.green()), 0., 1.);
                const double share = std::max(part, green);
                const auto is = mixed(accent, share);
                if (std::abs(qRed(is) - qRed(*p)) < 8 && std::abs(qGreen(is) - qGreen(*p)) < 8 && std::abs(qBlue(is) - qBlue(*p)) < 8) *p = mixed(thin, share);
            }
    }
    auto done = QPixmap::fromImage(image);
    done.setDevicePixelRatio(picture.devicePixelRatio());
    return done;
}

// ---- The figure

struct FigurePane::Page : QWidget {
    Ball ball; // the body at the left
    QPixmap picture, gray;
    bool resting = false;
    QJsonArray places;
    std::function<void(const QString&)> chosen; // go there at once
    std::function<void(const QString&)> kept;   // a body that is clicked keeps its card
    std::function<void(const QString& line)> goes;
    std::function<card::Drawn(QPainter&, const QString&, const QRectF& at)> draws;
    QString open; // the body with the card
    card::Drawn card;
    std::function<void(const QString&, QPoint)> asked;
    // A long line of bodies is a strip that one can pull along.
    QJsonObject strip;
    std::function<void(double columns, bool over)> pulled; // since the pull began
    std::optional<QPointF> held;
    bool pulling = false;
    double column() const { return strip["column"].toDouble(); }
    bool onStrip(QPointF p) const {
        p *= picture.devicePixelRatio();
        return !strip.isEmpty() && p.x() >= strip["left"].toDouble() && p.x() <= strip["right"].toDouble();
    }

    explicit Page(const Look& look) : ball(this, look) { setMouseTracking(true), ball.changed = [this] { update(); }; }
    static QRectF area(const QJsonObject& o) { return {o["x"].toDouble(), o["y"].toDouble(), o["width"].toDouble(), o["height"].toDouble()}; }
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.drawPixmap(0, 0, resting ? gray : picture);
        ball.paint(g, resting);
        card = {};
        for (const auto& v : places) {
            const auto o = v.toObject();
            if (open.isEmpty() || o["what"] != "body" || o["body"] != open) continue;
            const auto at = area(o);
            const double fine = picture.devicePixelRatio();
            card = draws(g, open, {at.topLeft() / fine, at.size() / fine});
            break;
        }
    }
    void close() { open.clear(), update(); }
    // The smallest place that holds the point, a little wider than it is drawn.
    QJsonObject place(QPointF p) const {
        p *= picture.devicePixelRatio(); // the map counts the pixels of the picture
        QJsonObject found;
        double least = 0;
        for (const auto& v : places) {
            const auto o = v.toObject();
            const auto at = area(o);
            const double wide = at.width() * at.height();
            if (o.contains("body") && at.adjusted(-5, -5, 5, 5).contains(p) && (found.isEmpty() || wide < least)) found = o, least = wide;
        }
        return found;
    }
    QString body(QPointF p) const { return card.box.contains(p) ? QString() : place(p)["body"].toString(); }
    const card::Way* way(QPointF p) const {
        for (const auto& w : card.ways)
            if (w.box.contains(p)) return &w;
        return nullptr;
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && !card.box.contains(e->position()) && ball.press(e->position())) return;
        if (e->button() == Qt::LeftButton && onStrip(e->position()) && !card.box.contains(e->position())) held = e->globalPosition();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const double far = held ? (held->x() - e->globalPosition().x()) * picture.devicePixelRatio() : 0;
        if (held && (pulling || std::abs(far) > 6)) return pulling = true, setCursor(Qt::ClosedHandCursor), pulled(far / column(), false);
        if (ball.holds()) return void(ball.move(e->position()));
        if (card.box.contains(e->position())) return ball.leave(), setCursor(way(e->position()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (ball.move(e->position())) return;
        setCursor(body(e->position()).isEmpty() ? onStrip(e->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor : Qt::PointingHandCursor);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        const auto from = std::exchange(held, {});
        if (std::exchange(pulling, false)) return setCursor(Qt::OpenHandCursor), pulled((from->x() - e->globalPosition().x()) * picture.devicePixelRatio() / column(), true);
        if (e->button() != Qt::LeftButton || ball.release(e->position())) return;
        if (const auto* to = way(e->position())) {
            const auto line = to->line; // the card goes with it
            return close(), goes(line);
        }
        if (card.box.contains(e->position())) return;
        const auto at = place(e->position());
        const auto id = at["body"].toString(), what = at["what"].toString();
        if (id.isEmpty()) return close();
        // The path at the top and the sign for the way up lead there at once.
        what == "breadcrumb" || what == "up" ? chosen(id) : kept(id);
    }
    void leaveEvent(QEvent*) override { ball.leave(); }
    void contextMenuEvent(QContextMenuEvent* e) override { asked(body(e->pos()), e->globalPos()); }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        QToolTip::showText(help->globalPos(), body(help->pos()), this);
        return true;
    }
};

FigurePane::FigurePane(Link& link, const Look& look, const QString& program) : link(link), look(look), program(program), page(new Page(look)), scroll(new QScrollArea),
      // In memory, where there is such a folder.
      folder((QFileInfo("/dev/shm").isWritable() ? QString("/dev/shm") : QDir::tempPath()) + "/navigator-XXXXXX") {
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->addWidget(scroll);
    scroll->setWidget(page), scroll->setFrameShape(QFrame::NoFrame), scroll->setAlignment(Qt::AlignCenter), scroll->setFocusPolicy(Qt::NoFocus);
    setFocusProxy(scroll); // the arrows move it, if it is larger than the pane
    page->chosen = [this](const QString& id) { this->link.now["asks"].toString() == "body" ? this->link.send(id) : this->link.send("at " + id, "system"); };
    page->kept = [this](const QString& id) {
        if (this->link.now["asks"].toString() == "body") return page->chosen(id);
        page->open = id, page->update();
    };
    page->ball.send = [this](const QString& line) { this->link.send(line, "system"); };
    page->ball.chosen = page->kept;
    page->goes = [this](const QString& line) { this->link.send(line, "system"); };
    page->draws = [this](QPainter& g, const QString& id, const QRectF& at) {
        for (const auto& b : this->link.now["bodies"].toArray()) {
            if (b.toObject()["id"] != id) continue;
            const auto room = page->ball.beside(id, QRectF(page->visibleRegion().boundingRect()).adjusted(8, 8, -8, -8));
            const auto drawn = card::draw(g, this->look, QColor(page->resting ? this->look.thin : this->look.accent), b.toObject(), at.center(), std::min(at.width(), at.height()) / 2, room, card::waysOf(this->link, id, page->ball.spot(id)), page->ball.rows(id));
            if (this->link.tell) {
                QJsonArray ways;
                for (const auto& w : drawn.ways) ways.append(QJsonObject{{"way", w.name}, {"line", w.line}, {"x", w.box.center().x()}, {"y", w.box.center().y()}});
                this->link.tell(QJsonDocument(QJsonObject{{"card", id}, {"ways", ways}}).toJson(QJsonDocument::Compact));
            }
            return drawn;
        }
        return card::Drawn{};
    };
    page->pulled = [this](double columns, bool over) {
        if (!moving) moving = true, begun = page->strip["from"].toDouble();
        move(begun + columns, over);
    };
    // The wheel moves the strip along, if it is turned sideways or with Shift.
    settle.setSingleShot(true), settle.setInterval(400);
    settle.callOnTimeout(this, [this] { move(from, true); });
    page->asked = [this](const QString& id, QPoint at) { ask(at, id); };
    soon.setSingleShot(true), soon.setInterval(150);
    soon.callOnTimeout(this, [this] { draw(); });
    connect(&drawing, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) trouble("The figure needs python3: " + drawing.errorString());
    });
    // It stays and draws one picture after another. It ends with this window.
    connect(&drawing, &QProcess::readyReadStandardOutput, this, [this] {
        while (drawing.canReadLine()) take(QJsonDocument::fromJson(drawing.readLine()).object()["error"].toString());
    });
    connect(&drawing, &QProcess::finished, this, [this] {
        busy = false;
        trouble("The figure is no longer drawn: " + QString::fromUtf8(drawing.readAllStandardError()).trimmed().section('\n', -1));
    });
    link.listeners.push_back([this](const QJsonObject& o) {
        const auto key = o["changed"].toString();
        if (key == "at" || key == "seed") page->close();
        if (o.contains("now") || key == "at" || key == "bodies" || key == "passing" || key == "seed" || key == "about") written = false;
        if (o.contains("now") || key == "at" || key == "bodies" || key == "plates" || key == "passing" || key == "from" || key == "seed" || key == "about" || key == "settings") QTimer::singleShot(0, this, [this] { draw(); });
    });
}

FigurePane::~FigurePane() { figure::end(drawing); }

void FigurePane::active(bool is) { page->resting = !is, page->update(); }

void FigurePane::keyPressEvent(QKeyEvent* e) {
    if (e->key() != Qt::Key_Escape || page->open.isEmpty()) return e->ignore();
    page->close();
}

void FigurePane::move(double to, bool over) {
    const double most = std::max(0., page->strip["of"].toDouble() - page->strip["columns"].toDouble());
    from = std::clamp(to, 0., most);
    if (!over) return draw();
    moving = false, settle.stop();
    link.send("pan " + QString::number(from, 'f', 2), "system");
}

void FigurePane::wheelEvent(QWheelEvent* e) {
    const auto turned = e->angleDelta();
    const double notches = (turned.x() ? turned.x() : e->modifiers() & Qt::ShiftModifier ? turned.y() : 0) / 120.;
    if (!notches || page->strip.isEmpty()) return e->ignore();
    if (!moving) moving = true, from = page->strip["from"].toDouble();
    settle.start();
    move(from - notches, false);
}

void FigurePane::ask(const QPoint& at, const QString& id) {
    QMenu menu(this);
    if (!id.isEmpty()) link.menu(menu, id), menu.addSeparator();
    if (more) more(menu);
    menu.exec(at);
}

void FigurePane::draw() {
    if (!link.now.contains("bodies") || !isVisible()) return;
    if (busy) return void(stale = true);
    stale = false;
    // An upright scroll bar takes room, and always has it.
    const int width = int((scroll->maximumViewportSize().width() - scroll->verticalScrollBar()->sizeHint().width()) * devicePixelRatioF() / letters::whole(devicePixelRatioF()));
    const auto data = folder.filePath("system.jsonl");
    if (!std::exchange(written, true)) {
        title = figure::title(link.now);
        if (const auto why = figure::write(data, link.now, link.now["at"].toString()); !why.isEmpty()) return trouble(why);
        page->ball.ask(link.now["at"].toString(), data);
    }
    auto now = link.now;
    if (moving) now["from"] = from; // the line hears of it when the move is over
    auto words = figure::arguments(program, data, now, now["at"].toString(), look.mode, width, folder.filePath("figure"), folder.filePath("map")).mid(1);
    if (valued) words << "--valued";
    // The map beside a body: open where nothing circles it, unless somebody has decided otherwise.
    const auto all = now["bodies"].toArray();
    const bool others = std::any_of(all.begin(), all.end(), [&](const auto& b) { const auto o = b.toObject(); return o["parent"] == now["at"] && o["kind"] != "ring"; });
    words << "--turning" << "--atlas" << now["settings"].toObject()[others ? "atlas-with-others" : "atlas"].toString(others ? "closed" : "open");
    // Bare bytes are faster than a PNG, but there are only dark ones.
    if (look.mode == "dark") words.replace(words.indexOf("--draw"), "--raw");
    if (drawing.state() == QProcess::NotRunning) drawing.start("python3", {program, "--serve"});
    drawing.write(QJsonDocument(QJsonArray::fromStringList(words)).toJson(QJsonDocument::Compact) + "\n");
    busy = true, asked = now["at"].toString();
}

void FigurePane::take(const QString& error) {
    busy = false;
    if (stale) QTimer::singleShot(0, this, [this] { draw(); }); // something changed meanwhile
    if (!error.isEmpty()) return trouble(error);
    QFile map(folder.filePath("map")), bare(folder.filePath("figure"));
    if (!map.open(QIODevice::ReadOnly)) return trouble("The figure cannot be read.");
    const auto what = QJsonDocument::fromJson(map.readAll()).object();
    if (const int wide = what["width"].toInt(), high = what["height"].toInt(); look.mode != "dark") page->picture.load(folder.filePath("figure-light.png"));
    else if (bare.open(QIODevice::ReadOnly) && wide > 0 && bare.size() == qint64(wide) * high * 4) {
        const auto bytes = bare.readAll();
        page->picture = QPixmap::fromImage(QImage(reinterpret_cast<const uchar*>(bytes.constData()), wide, high, QImage::Format_RGBX8888).copy());
    } else return trouble("The figure cannot be read.");
    page->places = what["places"].toArray(), page->strip = what["strip"].toObject();
    page->picture.setDevicePixelRatio(devicePixelRatioF() / letters::whole(devicePixelRatioF()));
    page->gray = rested(page->picture, what["accents"].toArray(), look);
    page->resize(page->picture.deviceIndependentSize().toSize());
    page->ball.put(page->places, page->picture.devicePixelRatio()), page->ball.tell = link.tell;
    page->update();
    const auto bodies = what["bodies"].toArray();
    if (drawn) drawn(page->size());
    if (!link.tell) return;
    const auto plates = std::count_if(page->places.begin(), page->places.end(), [](const auto& p) { return p.toObject()["drawn"].toBool(); });
    link.tell(QJsonDocument(QJsonObject{{"shows", asked}, {"title", title}, {"mode", look.mode}, {"width", page->width()}, {"room", scroll->viewport()->width()}, {"places", page->places.size()}, {"plates", int(plates)}, {"from", page->strip["from"]}, {"of", page->strip["of"]},
                                                 {"back", int(std::count_if(bodies.begin(), bodies.end(), [](const auto& b) { return b.toObject()["back"].toBool(); }))}}).toJson(QJsonDocument::Compact));
}

// ---- The line

LinePane::LinePane(Link& link, const Look& look, const QString& program)
    : link(link), look(look), program(program), past(new Past(look)), prompt(new QLabel(">")), choices(new QLabel), entry(new Entry) {
    entry->cursor = [this] { return QColor(entry->resting ? this->look.thin : this->look.accent); };
    past->installEventFilter(entry);
    past->copy = [this](const QString& text) { QGuiApplication::clipboard()->setText(text), note("Copied: " + text); };
    past->send = [this](const QString& text) { this->link.send(text); };
    if (link.tell) past->tell = [this, last = QString()](const QString& text) mutable { if (std::exchange(last, text) != text) this->link.tell(QJsonDocument(QJsonObject{{"past", text}}).toJson(QJsonDocument::Compact)); };
    choices->setTextFormat(Qt::RichText), choices->setWordWrap(true), choices->setFocusPolicy(Qt::NoFocus);
    choices->setTextInteractionFlags(Qt::LinksAccessibleByMouse), choices->hide();
    bottom->addWidget(prompt), bottom->addWidget(entry, 1);
    resized();
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->setSpacing(0);
    all->addWidget(past, 1), all->addWidget(choices), all->addLayout(bottom);
    setFocusProxy(entry);

    entry->history = &link.history;
    entry->escape = [this] { this->link.send("\x1b"); };
    entry->tidy = [this] { past->clear(); };
    entry->ask = [this](const QString& text) { this->link.send("\t" + text); };
    entry->offer = [this](const QStringList& names) { offer(QJsonArray::fromStringList(names)); };
    connect(entry, &QLineEdit::returnPressed, this, [this] { this->link.send(entry->text()), entry->clear(), entry->back = 0; });
    // An answer goes off at once. A name that Tab has offered only completes the line.
    connect(choices, &QLabel::linkActivated, this, [this](const QString& to) {
        const auto option = QUrl::fromPercentEncoding(to.toLatin1()), text = entry->text();
        if (!this->link.now["prompt"].toString().isEmpty() && text.isEmpty()) return this->link.send(option);
        entry->setText(text.left(text.lastIndexOf(' ') + 1) + option + " ");
        entry->setFocus(), offer(this->link.now["options"].toArray());
    });
    past->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(past, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QMenu menu(this);
        menu.addAction("Copy all that shows", [this] { QGuiApplication::clipboard()->setText(past->text()); });
        auto* how = menu.addMenu("How much shows");
        const auto is = this->link.now["settings"].toObject()["lines"].toString("summary");
        for (const auto& [word, what] : {std::pair{"quiet", "What was typed, and faults"}, {"summary", "Also what the panes did"}, {"all", "Everything, also how the view moved"}}) {
            auto* one = how->addAction(what, [this, word] { this->link.send(QString("set lines ") + word, "line"); });
            one->setCheckable(true), one->setChecked(is == word);
        }
        if (more) menu.addSeparator(), more(menu);
        menu.exec(past->mapToGlobal(at));
    });
    link.listeners.push_back([this](const QJsonObject& change) { hear(change); });
}

void LinePane::resized() {
    past->resized();
    for (QWidget* w : {static_cast<QWidget*>(choices), static_cast<QWidget*>(prompt), static_cast<QWidget*>(entry)}) w->setFont(letters::font(look.small, look.scale));
    // The sign and the words begin where they do in the history.
    const auto [sign, words] = past->begins();
    const int gap = words - sign - prompt->fontMetrics().horizontalAdvance('>') - 2; // 2: inside of a QLineEdit
    bottom->setContentsMargins(sign, 2, 4, int(std::lround(8 * letters::unit(look.small, look.scale)))), bottom->setSpacing(std::max(0, gap));
    choices->setContentsMargins(words, 2, 4, 2);
}

// With Ctrl the wheel changes the size, as elsewhere. The history lets it through.
void LinePane::wheelEvent(QWheelEvent* e) {
    if (!(e->modifiers() & Qt::ControlModifier) || !sized) return e->ignore();
    turned += e->angleDelta().y();
    if (const int steps = turned / 120) turned -= 120 * steps, sized(steps);
}

void LinePane::active(bool is) {
    past->active(is), rest(prompt, !is);
    entry->resting = !is, entry->update();
}

int LinePane::lowest() const { return past->lines(8) + 12 + entry->sizeHint().height() + 4; }

void LinePane::hear(const QJsonObject& o) {
    if (o.contains("now")) {
        past->showing(link.now["settings"].toObject()["lines"].toString());
        for (const auto& e : link.now["entries"].toArray()) past->entry(e.toObject());
    }
    if (o["changed"] == "settings") past->showing(o["to"].toObject()["lines"].toString());
    if (o.contains("now") || o.contains("prompt") || o["changed"] == "at" || o["changed"] == "bodies") ask();
    if (o.contains("entry")) past->entry(o["entry"].toObject()), inside = !o["entry"].toObject()["done"].toBool();
    for (const char* key : {"said", "refused"}) // the entry says it, unless no command did
        if (!inside && o.contains(key)) note(o[key].toString());
    if (o.contains("picture")) o["plate"].toBool() ? paste(o["picture"].toString(), o["of"].toString()) : put(o["of"].toString());
    if (o.contains("completed")) entry->answer(o["of"].toString(), o["completed"].toString(), o["offers"].toVariant().toStringList());
}

void LinePane::ask() {
    const auto question = link.now["prompt"].toString();
    // Where one is, from where short names go.
    const auto at = link.now["at"].toString();
    prompt->setText(!question.isEmpty() ? question : at.isEmpty() || at == link.now["bodies"].toArray()[0].toObject()["id"].toString() ? ">" : at + " >");
    entry->setPlaceholderText(question.isEmpty() ? "type a word, or help" : "");
    offer(link.now["options"].toArray());
}

void LinePane::offer(const QJsonArray& options) {
    QStringList links;
    for (const auto& o : options)
        links << QString("<a href=\"%1\" style=\"color:%2; text-decoration:none\">%3</a>").arg(QString::fromLatin1(QUrl::toPercentEncoding(o.toString())), look.thin, o.toString().toHtmlEscaped());
    choices->setText(links.join("&nbsp; ")), choices->setVisible(!links.isEmpty());
}

void LinePane::note(const QString& text) { past->note(text); }

// Drawn here once more, for the width of the history, since letters of whole
// pixels do not shrink well. It stays as it was.
void LinePane::put(const QString& of) {
    if (!pictures++ && past->sight() < past->lines(12) && grow) grow();
    const auto file = folder.filePath(QString("snapshot-%1").arg(pictures));
    if (const auto why = figure::write(file + ".jsonl", link.now, of); !why.isEmpty()) return note(why);
    const int place = past->note("the figure is being drawn"); // more lines may come before it is there
    const double fine = devicePixelRatioF() / letters::whole(devicePixelRatioF()); // pixels of the picture for one of Qt's
    const int room = int(past->room() * fine);
    auto* run = new QProcess(this);
    connect(run, &QProcess::finished, this, [=, this](int) {
        QImage picture(file + "-" + look.mode + ".png");
        picture.setDevicePixelRatio(fine);
        run->deleteLater();
        if (picture.isNull()) return void(note("The snapshot cannot be drawn."));
        past->picture(place, picture);
        if (link.tell) link.tell(QString("{\"snapshot\":\"%1\",\"width\":%2,\"room\":%3}").arg(of).arg(picture.width()).arg(room));
    });
    run->start("python3", figure::arguments(program, file + ".jsonl", link.now, of, look.mode, room, file));
}

// A body drawn large is there already, and only gets smaller here.
void LinePane::paste(const QString& file, const QString& of) {
    if (!pictures++ && past->sight() < past->lines(12) && grow) grow();
    QImage picture(file);
    if (picture.isNull()) return note("The picture of " + of + " cannot be read.");
    const int place = past->note(of);
    QTimer::singleShot(100, this, [=, this]() mutable { // the pane has its new height then
        const double fine = devicePixelRatioF() / letters::whole(devicePixelRatioF());
        const QSize room(int(past->room() * fine), int(std::max(past->sight(), past->lines(8)) * fine));
        if (picture.width() > room.width() || picture.height() > room.height()) picture = picture.scaled(room, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        picture.setDevicePixelRatio(fine);
        past->picture(place, picture);
        if (link.tell) link.tell(QString("{\"pasted\":\"%1\",\"width\":%2}").arg(of).arg(picture.width()));
    });
}

// ---- The values

ValuesPane::ValuesPane(Link& link, const Look& look) : link(link), look(look), title(new QLabel), rows(new QTreeWidget) {
    setFocusProxy(rows);
    resized();
    rows->setColumnCount(3), rows->setHeaderHidden(true), rows->setRootIsDecorated(false), rows->setIndentation(0);
    rows->setFrameShape(QFrame::NoFrame), rows->setFocusPolicy(Qt::NoFocus), rows->setSelectionMode(QAbstractItemView::NoSelection), rows->setContextMenuPolicy(Qt::CustomContextMenu);
    rows->header()->setStretchLastSection(false), rows->header()->setSectionResizeMode(QHeaderView::ResizeToContents), rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->setSpacing(0), all->addWidget(title), all->addWidget(rows, 1);
    connect(rows, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* row) {
        if (row->data(0, Qt::UserRole).toBool()) return whole = !whole, QTimer::singleShot(0, this, [this] { show(); });
        this->link.send("why " + this->link.now["at"].toString() + "." + row->text(0), "values");
    });
    connect(rows, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const auto* row = rows->itemAt(at);
        if (!row || row->data(0, Qt::UserRole).toBool()) return;
        const auto name = this->link.now["at"].toString() + "." + row->text(0);
        QMenu menu(this);
        menu.addSection(name);
        menu.addAction("State it", [this, name] { this->link.send("state " + name, "values"); if (this->link.typing) this->link.typing(); });
        menu.addAction("Why", [this, name] { this->link.send("why " + name, "values"); });
        menu.exec(rows->viewport()->mapToGlobal(at));
    });
    link.listeners.push_back([this](const QJsonObject& o) {
        const auto key = o["changed"].toString();
        if (o.contains("now") || key == "at" || key == "bodies") show();
    });
}

void ValuesPane::resized() {
    title->setFont(letters::font(look.large, look.scale)), title->setContentsMargins(8, 8, 8, 4);
    rows->setFont(letters::font(look.small, look.scale)), rows->setMinimumWidth(0);
    show();
}

void ValuesPane::active(bool is) { resting = !is, rest(title, resting), show(); }

void ValuesPane::show() {
    const auto at = link.now["at"].toString();
    title->setText(at);
    rows->clear();
    for (const auto& b : link.now["bodies"].toArray()) {
        const auto body = b.toObject();
        if (body["id"] != at) continue;
        int left = 0;
        for (const auto& name : knownFirst(body.keys())) {
            const auto v = body[name].toObject();
            if (!body[name].isObject()) continue;
            if (!whole && !known.contains(name) && v["origin"] != "stated") { ++left; continue; }
            const auto origin = v["origin"].toString();
            const bool none = v["value"].isNull() || v["value"].isUndefined();
            const auto value = none ? "-" : v["value"].isString() ? v["value"].toString() : QString::number(v["value"].toDouble(), 'g', 5);
            // The signs of the figure.
            auto* row = new QTreeWidgetItem(rows, {name, (none ? "" : origin == "drawn" ? "*" : origin == "follows" ? "=" : "") + value, v["unit"].toString()});
            row->setToolTip(1, none ? v["none"].toString() : origin);
        }
        auto* more = new QTreeWidgetItem(rows, {whole ? "fewer" : "more", whole ? QString() : QString::number(left)});
        more->setData(0, Qt::UserRole, true), more->setForeground(0, QColor(resting ? look.thin : look.accent)), more->setForeground(1, more->foreground(0));
        int wide = rows->verticalScrollBar()->sizeHint().width() + 8;
        for (int k = 0; k < 3; ++k) rows->resizeColumnToContents(k), wide += rows->columnWidth(k);
        rows->setMinimumWidth(std::max(rows->minimumWidth(), wide)); // so that it does not jump from body to body
    }
}
