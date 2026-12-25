#include "panes.h"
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

void Link::hear() {
    while (socket.canReadLine()) {
        const auto o = QJsonDocument::fromJson(socket.readLine()).object();
        if (o.contains("now")) {
            now = o["now"].toObject();
            for (const auto& e : now["entries"].toArray())
                if (e.toObject()["by"].toString().isEmpty()) history << e.toObject()["command"].toString();
        }
        if (const auto key = o["changed"].toString(); !key.isEmpty()) now[key] = o["to"];
        if (o.contains("prompt")) now["prompt"] = o["prompt"], now["asks"] = o["asks"], now["options"] = o["options"];
        // What the arrow up brings back is what somebody typed.
        if (const auto e = o["entry"].toObject(); !e.isEmpty() && !e["done"].toBool() && e["by"].toString().isEmpty()) history << e["command"].toString();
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

void rest(QWidget* w, bool is) {
    w->setProperty("rest", is);
    w->style()->unpolish(w), w->style()->polish(w), w->update();
}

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
    QPixmap picture, gray;
    bool resting = false;
    QJsonArray places;
    std::function<void(const QString&)> chosen;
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

    Page() { setMouseTracking(true); }
    void paintEvent(QPaintEvent*) override { QPainter(this).drawPixmap(0, 0, resting ? gray : picture); }
    // The smallest place that holds the point, a little wider than it is drawn.
    QString body(QPointF p) const {
        p *= picture.devicePixelRatio(); // the map counts the pixels of the picture
        QString found;
        double least = 0;
        for (const auto& v : places) {
            const auto o = v.toObject();
            const QRectF at(o["x"].toDouble(), o["y"].toDouble(), o["width"].toDouble(), o["height"].toDouble());
            const double area = at.width() * at.height();
            if (o.contains("body") && at.adjusted(-5, -5, 5, 5).contains(p) && (found.isEmpty() || area < least)) found = o["body"].toString(), least = area;
        }
        return found;
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && onStrip(e->position())) held = e->globalPosition();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const double far = held ? (held->x() - e->globalPosition().x()) * picture.devicePixelRatio() : 0;
        if (held && (pulling || std::abs(far) > 6)) return pulling = true, setCursor(Qt::ClosedHandCursor), pulled(far / column(), false);
        setCursor(body(e->position()).isEmpty() ? onStrip(e->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor : Qt::PointingHandCursor);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        const auto from = std::exchange(held, {});
        if (std::exchange(pulling, false)) return setCursor(Qt::OpenHandCursor), pulled((from->x() - e->globalPosition().x()) * picture.devicePixelRatio() / column(), true);
        if (const auto id = body(e->position()); e->button() == Qt::LeftButton && !id.isEmpty()) chosen(id);
    }
    void contextMenuEvent(QContextMenuEvent* e) override { asked(body(e->pos()), e->globalPos()); }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        QToolTip::showText(help->globalPos(), body(help->pos()), this);
        return true;
    }
};

FigurePane::FigurePane(Link& link, const Look& look, const QString& program) : link(link), look(look), program(program), page(new Page), scroll(new QScrollArea),
      // In memory, where there is such a folder.
      folder((QFileInfo("/dev/shm").isWritable() ? QString("/dev/shm") : QDir::tempPath()) + "/navigator-XXXXXX") {
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->addWidget(scroll);
    scroll->setWidget(page), scroll->setFrameShape(QFrame::NoFrame), scroll->setAlignment(Qt::AlignCenter), scroll->setFocusPolicy(Qt::NoFocus);
    setFocusProxy(scroll); // the arrows move it, if it is larger than the pane
    page->chosen = [this](const QString& id) { this->link.now["asks"].toString() == "body" ? this->link.send(id) : this->link.send("at " + id, "system"); };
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
        if (o.contains("now") || key == "at" || key == "bodies" || key == "passing" || key == "seed" || key == "about") written = false;
        if (o.contains("now") || key == "at" || key == "bodies" || key == "plates" || key == "passing" || key == "from" || key == "seed" || key == "about") QTimer::singleShot(0, this, [this] { draw(); });
    });
}

FigurePane::~FigurePane() { figure::end(drawing); }

void FigurePane::active(bool is) { page->resting = !is, page->update(); }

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
    }
    auto now = link.now;
    if (moving) now["from"] = from; // the line hears of it when the move is over
    auto words = figure::arguments(program, data, now, now["at"].toString(), look.mode, width, folder.filePath("figure"), folder.filePath("map")).mid(1);
    // Bare bytes are faster than a PNG, but there are only dark ones.
    if (look.mode == "dark") words.replace(words.indexOf("--draw"), "--raw");
    if (drawing.state() == QProcess::NotRunning) drawing.start("python3", {program, "--serve"});
    drawing.write(QJsonDocument(QJsonArray::fromStringList(words)).toJson(QJsonDocument::Compact) + "\n");
    busy = true;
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
    page->update();
    const auto bodies = what["bodies"].toArray();
    if (drawn) drawn(page->size());
    if (!link.tell) return;
    const auto plates = std::count_if(page->places.begin(), page->places.end(), [](const auto& p) { return p.toObject()["drawn"].toBool(); });
    link.tell(QJsonDocument(QJsonObject{{"shows", link.now["at"]}, {"title", title}, {"mode", look.mode}, {"width", page->width()}, {"room", scroll->viewport()->width()}, {"places", page->places.size()}, {"plates", int(plates)}, {"from", page->strip["from"]}, {"of", page->strip["of"]},
                                                 {"back", int(std::count_if(bodies.begin(), bodies.end(), [](const auto& b) { return b.toObject()["back"].toBool(); }))}}).toJson(QJsonDocument::Compact));
}

// ---- The line

// Up and Down go through the history of everybody, Escape ends a word that asks.
struct LinePane::Entry : QLineEdit {
    const Look& look;
    explicit Entry(const Look& look) : look(look) {}
    QStringList* history = nullptr;
    qsizetype back = 0;
    QString begun;
    bool resting = false;
    std::function<void()> escape, tab;
    bool focusNextPrevChild(bool) override { return false; } // Tab completes
    // Keys always go to the line, also after a click into the history. Up and Down
    // recall what was typed there, too, and Page Up and Page Down scroll.
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() != QEvent::KeyPress) return false;
        const auto* key = static_cast<QKeyEvent*>(e);
        const bool recalls = key->key() == Qt::Key_Up || key->key() == Qt::Key_Down;
        if ((key->text().isEmpty() && !recalls) || key->modifiers() & Qt::ControlModifier) return false;
        setFocus();
        return QApplication::sendEvent(this, e);
    }
    // The cursor of Qt has the color of the text, and is not there without the keys.
    void paintEvent(QPaintEvent* e) override {
        QLineEdit::paintEvent(e);
        const auto at = cursorRect();
        QPainter(this).fillRect(QRect(at.center().x() - 1, at.top(), 2, at.height()), QColor(resting ? look.thin : look.accent));
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape) return clear(), back = 0, escape();
        if (e->key() == Qt::Key_Tab) return tab();
        if (e->key() != Qt::Key_Up && e->key() != Qt::Key_Down) return QLineEdit::keyPressEvent(e);
        if (!back) begun = text(); // what one was typing comes back at the end
        back = std::clamp<qsizetype>(back + (e->key() == Qt::Key_Up ? 1 : -1), 0, history->size());
        setText(back ? (*history)[history->size() - back] : begun);
    }
};

LinePane::LinePane(Link& link, const Look& look, const QString& program)
    : link(link), look(look), program(program), past(new Past(look)), prompt(new QLabel(">")), choices(new QLabel), entry(new Entry(look)) {
    past->installEventFilter(entry);
    past->setMinimumHeight(past->lines(2));
    past->copy = [this](const QString& text) { QGuiApplication::clipboard()->setText(text), note("Copied: " + text); };
    if (link.tell) past->tell = [this, last = QString()](const QString& text) mutable { if (std::exchange(last, text) != text) this->link.tell(QJsonDocument(QJsonObject{{"past", text}}).toJson(QJsonDocument::Compact)); };
    choices->setFont(letters::font(look.small, look.scale)), choices->setTextFormat(Qt::RichText), choices->setWordWrap(true), choices->setFocusPolicy(Qt::NoFocus);
    choices->setTextInteractionFlags(Qt::LinksAccessibleByMouse), choices->setContentsMargins(4, 2, 4, 2), choices->hide();
    prompt->setFont(letters::font(look.large, look.scale)), entry->setFont(letters::font(look.large, look.scale));
    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(4, 0, 4, 4), bottom->setSpacing(6), bottom->addWidget(prompt), bottom->addWidget(entry, 1);
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0), all->setSpacing(0);
    all->addWidget(past, 1), all->addWidget(choices), all->addLayout(bottom);
    setFocusProxy(entry);

    entry->history = &link.history;
    entry->escape = [this] { this->link.send("\x1b"); };
    entry->tab = [this] { this->link.send("\t" + entry->text()); };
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
    if (o.contains("now") || o.contains("prompt")) ask();
    if (o.contains("entry")) past->entry(o["entry"].toObject()), inside = !o["entry"].toObject()["done"].toBool();
    for (const char* key : {"said", "refused"}) // the entry says it, unless no command did
        if (!inside && o.contains(key)) note(o[key].toString());
    if (o.contains("picture")) put(o["of"].toString());
    if (o.contains("completed")) entry->setText(o["completed"].toString()), offer(o["offers"].toArray());
}

void LinePane::ask() {
    const auto question = link.now["prompt"].toString();
    prompt->setText(question.isEmpty() ? ">" : question);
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
    if (!pictures++ && grow) grow();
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

// ---- The values

ValuesPane::ValuesPane(Link& link, const Look& look) : link(link), look(look), title(new QLabel), rows(new QTreeWidget) {
    setFocusProxy(rows);
    title->setFont(letters::font(look.large, look.scale)), title->setContentsMargins(8, 8, 8, 4);
    rows->setFont(letters::font(look.small, look.scale)), rows->setColumnCount(3), rows->setHeaderHidden(true), rows->setRootIsDecorated(false), rows->setIndentation(0);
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
