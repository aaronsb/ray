// A window on the command line. It holds nothing of its own: every click sends
// a line of text, and it draws what the line says there is. Another program
// draws the figure and tells what lies where.
#include <QApplication>
#include <QClipboard>
#include <QCommandLineParser>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontDatabase>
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
#include <QPlainTextEdit>
#include <QProcess>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTextOption>
#include <QTimer>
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
    std::function<void()> escape;
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() != QEvent::KeyPress || static_cast<QKeyEvent*>(e)->text().isEmpty() || static_cast<QKeyEvent*>(e)->modifiers() & Qt::ControlModifier) return false;
        setFocus();
        return QApplication::sendEvent(this, e);
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape) return clear(), back = 0, escape();
        if (e->key() != Qt::Key_Up && e->key() != Qt::Key_Down) return QLineEdit::keyPressEvent(e);
        back = std::clamp<qsizetype>(back + (e->key() == Qt::Key_Up ? 1 : -1), 0, history->size());
        setText(back ? (*history)[history->size() - back] : QString());
    }
};
} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCommandLineParser options;
    options.addOptions({{"socket", "The command line.", "file"}, {"draw", "The program that draws the figure.", "file"}, {"tell", "For tests: print what each figure shows."}});
    options.process(app);
    // As the figure has them (tools/navigator/painters.py).
    const bool light = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
    const QString mode = light ? "light" : "dark";
    app.setStyleSheet(light ? "QMainWindow, QScrollArea, QLineEdit, QPlainTextEdit, QLabel { background: #ffffff; color: #1a1a1a; border: 0 } QPlainTextEdit { border-top: 1px solid #cdcdcd } QLabel { color: #b0341e }"
                            : "QMainWindow, QScrollArea, QLineEdit, QPlainTextEdit, QLabel { background: #07090d; color: #d6d6cc; border: 0 } QPlainTextEdit { border-top: 1px solid #3d4653; color: #8b939e } QLabel { color: #ff6b4a }");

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
    auto* figure = new Figure;
    auto* scroll = new QScrollArea;
    scroll->setWidget(figure), scroll->setFrameShape(QFrame::NoFrame), scroll->setAlignment(Qt::AlignCenter);
    auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(13);
    auto* entry = new Entry;
    auto* past = new QPlainTextEdit;
    // Keys always go to the line, also after a click into the figure or the history.
    scroll->setFocusPolicy(Qt::NoFocus);
    past->installEventFilter(entry);
    past->setReadOnly(true), past->setFont(font), past->setMaximumBlockCount(2000), past->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    past->setFixedHeight(5 * QFontMetrics(font).lineSpacing() + 12);
    auto* below = new QWidget;
    auto* bottom = new QHBoxLayout(below);
    bottom->setContentsMargins(4, 0, 4, 4);
    auto* prompt = new QLabel(">");
    prompt->setFont(font), entry->setFont(font);
    bottom->addWidget(prompt), bottom->addWidget(entry, 1);
    rows->addWidget(scroll, 1), rows->addWidget(past), rows->addWidget(below);
    window.setCentralWidget(all);
    entry->setFocus();

    // All that is here comes from the line, and is only kept to draw it.
    QJsonObject now;
    QStringList history;
    QTemporaryDir folder;
    QProcess drawing;
    bool stale = false;
    // An upright scroll bar takes room, so a tall figure is drawn that much
    // narrower. Each figure can change that once, or it could go on for ever.
    bool tall = false, settled = false, first = true;
    constexpr int least = 960; // the narrowest figure
    const auto note = [&](const QString& text) { past->appendPlainText(text); };
    const auto draw = [&] {
        if (drawing.state() != QProcess::NotRunning) return void(stale = true);
        stale = false;
        const int width = scroll->maximumViewportSize().width() - (tall ? scroll->verticalScrollBar()->sizeHint().width() : 0);
        QFile data(folder.filePath("system.jsonl"));
        if (!data.open(QIODevice::WriteOnly)) return note(data.errorString());
        const auto seed = now["seed"].toString();
        data.write(QJsonDocument(QJsonObject{{"title", seed.contains('.') || seed.contains('/') ? seed.section('/', -1) : "Seed " + seed}}).toJson(QJsonDocument::Compact) + "\n");
        for (const auto& b : now["bodies"].toArray()) data.write(QJsonDocument(b.toObject()).toJson(QJsonDocument::Compact) + "\n");
        data.close();
        QStringList arguments{options.value("draw"), data.fileName(), "--at", now["at"].toString(), "--mode", mode, "--draw", folder.filePath("figure"), "--map", folder.filePath("map"), "--width", QString::number(std::max(least, width))};
        if (const auto plates = now["plates"].toString(); QFileInfo(plates).isDir()) arguments << "--plates" << plates;
        drawing.start("python3", arguments);
    };
    QObject::connect(&drawing, &QProcess::errorOccurred, &window, [&](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) note("The figure needs python3: " + drawing.errorString());
    });
    QObject::connect(&drawing, &QProcess::finished, &window, [&](int code) {
        if (stale) return draw(); // something changed meanwhile
        if (code) return note(QString::fromUtf8(drawing.readAllStandardError()).trimmed().section('\n', -1));
        QFile map(folder.filePath("map"));
        if (!map.open(QIODevice::ReadOnly) || !figure->picture.load(folder.filePath("figure-" + mode + ".png"))) return note("The figure cannot be read.");
        // The first figure may ask for a larger window, as far as the screen goes.
        const auto most = window.screen()->availableSize() * .95;
        if (std::exchange(first, false) && !window.isMaximized() && !window.isFullScreen())
            window.resize(window.size().expandedTo(figure->picture.size() + QSize(0, past->height() + below->sizeHint().height())).boundedTo(most));
        else if (const bool taller = figure->picture.height() > scroll->maximumViewportSize().height(); taller != tall && !settled)
            return tall = taller, settled = true, draw();
        settled = false;
        figure->places = QJsonDocument::fromJson(map.readAll()).object()["places"].toArray();
        figure->resize(figure->picture.size());
        figure->update();
        if (options.isSet("tell")) printf("%s\n", QJsonDocument(QJsonObject{{"shows", now["at"]}, {"width", figure->width()}, {"room", scroll->viewport()->width()}, {"places", figure->places.size()},
                                                 {"plates", int(std::count_if(figure->places.begin(), figure->places.end(), [](const auto& p) { return p.toObject()["drawn"].toBool(); }))}}).toJson(QJsonDocument::Compact).constData()), fflush(stdout);
    });
    const auto ask = [&] {
        const auto question = now["prompt"].toString();
        prompt->setText(question.isEmpty() ? ">" : question);
        QStringList some;
        for (const auto& o : now["options"].toArray()) some << o.toString();
        entry->setPlaceholderText(question.isEmpty() ? "type a word, or help" : some.mid(0, 10).join("  "));
    };
    // Pictures may come one after another.
    QFileSystemWatcher arrivals;
    QTimer soon;
    soon.setSingleShot(true), soon.setInterval(150);
    soon.callOnTimeout(&window, draw);
    QObject::connect(&arrivals, &QFileSystemWatcher::directoryChanged, &soon, [&] { soon.start(); });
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
                if (const auto plates = now["plates"].toString(); !plates.isEmpty()) arrivals.addPath(plates);
            }
            if (const auto key = o["changed"].toString(); !key.isEmpty()) now[key] = o["to"], other |= key == "at" || key == "bodies";
            if (o.contains("prompt")) now["prompt"] = o["prompt"], now["asks"] = o["asks"], now["options"] = o["options"], ask();
            if (o.contains("line")) history << o["line"].toString(), note("> " + o["line"].toString());
            // The figure shows what a table would say.
            if (const auto said = o["said"].toString(); !said.isEmpty() && !said.contains("\nbody ")) note(said);
            for (const char* key : {"refused", "ray"})
                if (o.contains(key)) note(o[key].toString());
        }
        if (other) draw();
    };
    QObject::connect(&line, &QLocalSocket::readyRead, &window, hear);
    entry->history = &history;
    entry->escape = [&] { send("\x1b"); };
    QObject::connect(entry, &QLineEdit::returnPressed, &window, [&] { send(entry->text()), entry->clear(), entry->back = 0; });

    // A click is a word, or the answer if the line asks for a body.
    figure->chosen = [&](const QString& id) { send(now["asks"].toString() == "body" ? id : "at " + id); };
    figure->asked = [&](const QString& id, QPoint at) {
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
