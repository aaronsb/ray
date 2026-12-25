// A window on the command line. It holds nothing of its own: every click sends
// a line of text, and it draws what the line says there is. Another program
// draws the figure and tells what lies where.
#include "figure.h"
#include "letters.h"
#include <QApplication>
#include <QClipboard>
#include <QCommandLineParser>
#include <QFile>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocalSocket>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTextEdit>
#include <QProcess>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextOption>
#include <QTimer>
#include <QUrl>
#include <QToolTip>
#include <QVBoxLayout>
#include <cstdio>
#include <functional>
#include <utility>

namespace {
struct Figure : QWidget {
    QPixmap picture;
    QJsonArray places;
    std::function<void(const QString&)> chosen;
    std::function<void(const QString&, QPoint)> asked;

    Figure() { setMouseTracking(true); }
    void paintEvent(QPaintEvent*) override { QPainter(this).drawPixmap(0, 0, picture); }
    // The smallest place that holds the point, a little wider than it is drawn.
    QString body(QPointF p) const {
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
    void mouseMoveEvent(QMouseEvent* e) override { setCursor(body(e->position()).isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor); }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (const auto id = body(e->position()); e->button() == Qt::LeftButton && !id.isEmpty()) chosen(id);
    }
    void contextMenuEvent(QContextMenuEvent* e) override {
        if (const auto id = body(e->pos()); !id.isEmpty()) asked(id, e->globalPos());
    }
    bool event(QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return QWidget::event(e);
        const auto* help = static_cast<QHelpEvent*>(e);
        QToolTip::showText(help->globalPos(), body(help->pos()), this);
        return true;
    }
};

struct Resized : QObject {
    std::function<void()> then;
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Resize) then();
        return false;
    }
};

// What the line at the bottom shows is the line of the program. Up and Down go
// through the history of everybody, Escape ends a word that asks.
struct Entry : QLineEdit {
    QStringList* history = nullptr;
    qsizetype back = 0;
    std::function<void()> escape, tab;
    bool focusNextPrevChild(bool) override { return false; } // Tab completes
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() != QEvent::KeyPress || static_cast<QKeyEvent*>(e)->text().isEmpty() || static_cast<QKeyEvent*>(e)->modifiers() & Qt::ControlModifier) return false;
        setFocus();
        return QApplication::sendEvent(this, e);
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape) return clear(), back = 0, escape();
        if (e->key() == Qt::Key_Tab) return tab();
        if (e->key() != Qt::Key_Up && e->key() != Qt::Key_Down) return QLineEdit::keyPressEvent(e);
        back = std::clamp<qsizetype>(back + (e->key() == Qt::Key_Up ? 1 : -1), 0, history->size());
        setText(back ? (*history)[history->size() - back] : QString());
    }
};
} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCommandLineParser options;
    options.addOptions({{"socket", "The command line.", "file"}, {"draw", "The program that draws the figure.", "file"}, {"tell", "For tests: print what each figure shows."}, {"letters", "Pixels per pixel of a letter, in the history and in the line.", "small,large", "1,2"}});
    options.process(app);
    const int small = std::clamp(options.value("letters").section(',', 0, 0).toInt(), 1, 4), large = std::clamp(options.value("letters").section(',', 1).toInt(), 1, 4);
    // As the figure has them (tools/navigator/painters.py).
    const bool light = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
    const QString mode = light ? "light" : "dark";
    app.setStyleSheet(light ? "QMainWindow, QScrollArea, QLineEdit, QTextEdit, QLabel { background: #ffffff; color: #1a1a1a; border: 0 } QTextEdit { border-top: 1px solid #cdcdcd } QLabel { color: #b0341e }"
                            : "QMainWindow, QScrollArea, QLineEdit, QTextEdit, QLabel { background: #07090d; color: #d6d6cc; border: 0 } QTextEdit { border-top: 1px solid #3d4653; color: #8b939e } QLabel { color: #ff6b4a }");

    QLocalSocket line;
    line.connectToServer(options.value("socket"));
    if (!line.waitForConnected(5000)) return fprintf(stderr, "No command line at %s: %s\n", qPrintable(options.value("socket")), qPrintable(line.errorString())), 2;
    line.write("hello navigator\n");
    const auto send = [&](const QString& text) { line.write(text.toUtf8() + "\n"); };

    QMainWindow window;
    window.setWindowTitle("Navigator");
    auto* all = new QWidget;
    auto* rows = new QVBoxLayout(all);
    rows->setContentsMargins(0, 0, 0, 0), rows->setSpacing(0);
    auto* page = new Figure;
    auto* scroll = new QScrollArea;
    scroll->setWidget(page), scroll->setFrameShape(QFrame::NoFrame), scroll->setAlignment(Qt::AlignCenter);
    auto* entry = new Entry;
    auto* past = new QTextEdit;
    // Keys always go to the line, also after a click into the figure or the history.
    scroll->setFocusPolicy(Qt::NoFocus);
    past->installEventFilter(entry);
    past->setReadOnly(true), past->setFont(letters::font(small)), past->document()->setMaximumBlockCount(2000), past->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    const int lines = 5 * QFontMetrics(past->font()).lineSpacing() + 12;
    past->setMinimumHeight(2 * lines / 5);
    auto* below = new QWidget;
    auto* bottom = new QHBoxLayout(below);
    bottom->setContentsMargins(4, 0, 4, 4);
    auto* prompt = new QLabel(">");
    prompt->setFont(letters::font(large)), entry->setFont(letters::font(large));
    bottom->addWidget(prompt), bottom->addWidget(entry, 1);
    // The border between the figure and the history can be dragged.
    auto* both = new QSplitter(Qt::Vertical);
    both->addWidget(scroll), both->addWidget(past);
    both->setStretchFactor(0, 1), both->setStretchFactor(1, 0), both->setChildrenCollapsible(false);
    both->setSizes({10000, lines});
    // What one can answer, each to click.
    auto* choices = new QLabel;
    choices->setFont(letters::font(small)), choices->setTextFormat(Qt::RichText), choices->setWordWrap(true), choices->setFocusPolicy(Qt::NoFocus);
    choices->setTextInteractionFlags(Qt::LinksAccessibleByMouse), choices->setContentsMargins(4, 2, 4, 2), choices->hide();
    rows->addWidget(both, 1), rows->addWidget(choices), rows->addWidget(below);
    window.setCentralWidget(all);
    entry->setFocus();

    QProcess drawing;
    bool stale = false;
    bool first = true;
    // All that is here comes from the line, and is only kept to draw it.
    QJsonObject now;
    QStringList history;
    QTemporaryDir folder;
    const auto note = [&](const QString& text) {
        // Plain text, and no markup that somebody may have written.
        QTextCursor end(past->document());
        end.movePosition(QTextCursor::End);
        if (!past->document()->isEmpty()) end.insertBlock();
        end.insertText(text);
        past->verticalScrollBar()->setValue(past->verticalScrollBar()->maximum());
    };
    // A snapshot is drawn here once more, for the width of the history, since
    // letters of whole pixels do not shrink well. It stays as it was.
    int pictures = 0;
    const auto put = [&](const QString& of) {
        // The first one asks for room, up to half of the window.
        if (!pictures++) both->setSizes({both->height() / 2, both->height() / 2});
        const auto file = folder.filePath(QString("snapshot-%1").arg(pictures));
        if (const auto why = figure::write(file + ".jsonl", now); !why.isEmpty()) return note(why);
        note("");
        QTextCursor place(past->document()); // more lines may come before it is drawn
        place.movePosition(QTextCursor::End);
        place.setKeepPositionOnInsert(true);
        const int room = past->viewport()->width() - past->verticalScrollBar()->sizeHint().width() - int(2 * past->document()->documentMargin());
        auto* run = new QProcess(&window);
        QObject::connect(run, &QProcess::finished, &window, [=, &options](int) mutable {
            const QImage picture(file + "-" + mode + ".png");
            run->deleteLater();
            if (picture.isNull()) return place.insertText("The snapshot cannot be drawn.");
            const QUrl name("snapshot:" + file);
            past->document()->addResource(QTextDocument::ImageResource, name, picture);
            place.insertImage(name.toString());
            past->verticalScrollBar()->setValue(past->verticalScrollBar()->maximum());
            if (options.isSet("tell")) printf("{\"snapshot\":\"%s\",\"width\":%d,\"room\":%d}\n", qPrintable(of), picture.width(), room), fflush(stdout);
        });
        run->start("python3", figure::arguments(options.value("draw"), file + ".jsonl", of, mode, room, now["plates"].toString(), file));
    };
    const auto draw = [&] {
        if (drawing.state() != QProcess::NotRunning) return void(stale = true);
        stale = false;
        // An upright scroll bar takes room, and always has it.
        const int width = scroll->maximumViewportSize().width() - scroll->verticalScrollBar()->sizeHint().width();
        const auto data = folder.filePath("system.jsonl");
        if (const auto why = figure::write(data, now); !why.isEmpty()) return note(why);
        drawing.start("python3", figure::arguments(options.value("draw"), data, now["at"].toString(), mode, width, now["plates"].toString(), folder.filePath("figure"), folder.filePath("map")));
    };
    QObject::connect(&drawing, &QProcess::errorOccurred, &window, [&](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) note("The figure needs python3: " + drawing.errorString());
    });
    QObject::connect(&drawing, &QProcess::finished, &window, [&](int code) {
        if (stale) return draw(); // something changed meanwhile
        if (code) return note(QString::fromUtf8(drawing.readAllStandardError()).trimmed().section('\n', -1));
        QFile map(folder.filePath("map"));
        if (!map.open(QIODevice::ReadOnly) || !page->picture.load(folder.filePath("figure-" + mode + ".png"))) return note("The figure cannot be read.");
        // The first figure may ask for a larger window, as far as the screen goes.
        const auto most = window.screen()->availableSize() * .95;
        if (std::exchange(first, false) && !window.isMaximized() && !window.isFullScreen())
            window.resize(window.size().expandedTo(page->picture.size() + QSize(0, both->handleWidth() + past->height() + below->sizeHint().height())).boundedTo(most));
        page->places = QJsonDocument::fromJson(map.readAll()).object()["places"].toArray();
        page->resize(page->picture.size());
        page->update();
        if (options.isSet("tell")) printf("%s\n", QJsonDocument(QJsonObject{{"shows", now["at"]}, {"width", page->width()}, {"room", scroll->viewport()->width()}, {"places", page->places.size()},
                                                 {"plates", int(std::count_if(page->places.begin(), page->places.end(), [](const auto& p) { return p.toObject()["drawn"].toBool(); }))}}).toJson(QJsonDocument::Compact).constData()), fflush(stdout);
    });
    const auto offer = [&](const QJsonArray& options) {
        QStringList links;
        for (const auto& o : options) links << QString("<a href=\"%1\" style=\"color:%2; text-decoration:none\">%3</a>").arg(QString::fromLatin1(QUrl::toPercentEncoding(o.toString())), light ? "#707070" : "#8b939e", o.toString().toHtmlEscaped());
        choices->setText(links.join("&nbsp; ")), choices->setVisible(!links.isEmpty());
    };
    const auto ask = [&] {
        const auto question = now["prompt"].toString();
        prompt->setText(question.isEmpty() ? ">" : question);
        offer(now["options"].toArray());
        entry->setPlaceholderText(question.isEmpty() ? "type a word, or help" : "");
    };
    QTimer soon;
    soon.setSingleShot(true), soon.setInterval(150);
    soon.callOnTimeout(&window, draw);
    Resized resized;
    resized.then = [&] { soon.start(); };
    scroll->installEventFilter(&resized);
    QObject::connect(&line, &QLocalSocket::disconnected, &app, &QCoreApplication::quit);
    const auto hear = [&] {
        bool other = false;
        while (line.canReadLine()) {
            const auto o = QJsonDocument::fromJson(line.readLine()).object();
            if (o.contains("now")) {
                now = o["now"].toObject(), other = true;
                for (const auto& h : now["history"].toArray()) history << h.toString(), note("> " + h.toString());
                ask();
            }
            if (const auto key = o["changed"].toString(); !key.isEmpty()) now[key] = o["to"], other |= key == "at" || key == "bodies" || key == "plates";
            if (o.contains("prompt")) now["prompt"] = o["prompt"], now["asks"] = o["asks"], now["options"] = o["options"], ask();
            if (o.contains("line")) history << o["line"].toString(), note("> " + o["line"].toString());
            // The figure shows what a table would say.
            if (const auto said = o["said"].toString(); !said.isEmpty() && !said.contains("\nbody ")) note(said);
            if (o.contains("picture")) put(o["of"].toString());
            if (o.contains("completed")) entry->setText(o["completed"].toString()), offer(o["offers"].toArray());
            if (o.contains("refused")) note(o["refused"].toString());
        }
        if (other) draw();
    };
    QObject::connect(&line, &QLocalSocket::readyRead, &window, hear);
    entry->history = &history;
    entry->escape = [&] { send("\x1b"); };
    entry->tab = [&] { send("\t" + entry->text()); };
    // An answer goes off at once. A name that Tab has offered only completes the line.
    QObject::connect(choices, &QLabel::linkActivated, &window, [&](const QString& link) {
        const auto option = QUrl::fromPercentEncoding(link.toLatin1());
        if (!now["prompt"].toString().isEmpty() && entry->text().isEmpty()) return send(option);
        const auto text = entry->text();
        entry->setText(text.left(text.lastIndexOf(' ') + 1) + option + " ");
        entry->setFocus(), offer(now["options"].toArray());
    });
    QObject::connect(entry, &QLineEdit::returnPressed, &window, [&] { send(entry->text()), entry->clear(), entry->back = 0; });

    // A click is a word, or the answer if the line asks for a body.
    page->chosen = [&](const QString& id) { send(now["asks"].toString() == "body" ? id : "at " + id); };
    page->asked = [&](const QString& id, QPoint at) {
        QMenu menu(&window);
        const auto word = [&](QMenu* in, const QString& label, const QString& text) { in->addAction(label, [&send, text] { send(text); }); };
        const auto no = [&](const QString& text) { menu.addAction(text)->setEnabled(false); };
        if (!history.isEmpty()) word(&menu, "Repeat: " + history.last(), "");
        menu.addSection(id);
        const auto shown = now["shown"].toString();
        if (id == shown) no("Ray's own planet stands in for " + id);
        const auto places = now["places"].toArray();
        if (shown.isEmpty()) no("Go there: Ray shows none of these bodies");
        else if (id != shown) no("Go there: Ray shows only " + shown + " so far");
        else if (places.isEmpty()) no("Go there: no scene is open, and scene NAME opens one");
        else {
            auto* there = menu.addMenu("Go there");
            for (const auto& p : places) word(there, p.toString() == "home" ? "where the scene starts" : p.toString(), "go " + id + " " + p.toString());
        }
        word(&menu, "Snapshot", "snapshot " + id);
        word(&menu, "State a value", "state " + id);
        word(&menu, "Why a value", "why " + id);
        no("Standpoint map: not made for a generated body yet");
        menu.addAction("Copy its data", [&] {
            for (const auto& b : now["bodies"].toArray())
                if (b.toObject()["id"] == id) QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(b.toObject()).toJson(QJsonDocument::Compact)));
        });
        menu.exec(at);
    };
    window.resize(1280, 860);
    window.show();
    hear();
    return app.exec();
}
