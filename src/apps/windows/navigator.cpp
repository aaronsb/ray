// The window of the navigator. Another program draws the figure and says what
// lies where. This one shows it, and turns clicks into another figure or into
// a command for Ray. It knows bodies by their id only.
#include <QApplication>
#include <QClipboard>
#include <QCommandLineParser>
#include <QFile>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QScrollArea>
#include <QSocketNotifier>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolTip>
#include <cstdio>
#include <functional>
#include <map>
#include <unistd.h>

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
        if (e->type() == QEvent::ToolTip) {
            const auto* help = static_cast<QHelpEvent*>(e);
            QToolTip::showText(help->globalPos(), body(help->pos()), this);
            return true;
        }
        return QWidget::event(e);
    }
};
} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCommandLineParser options;
    options.addOptions({{"system", "", "file"}, {"navigator", "", "file"}, {"shown", "", "id"}});
    options.process(app);
    const auto shown = options.value("shown");

    // Each body as it stands in the file, for the clipboard.
    std::map<QString, QByteArray> bodies;
    QFile file(options.value("system"));
    if (!file.open(QIODevice::ReadOnly)) return fprintf(stderr, "%s: %s\n", qPrintable(file.fileName()), qPrintable(file.errorString())), 2;
    while (!file.atEnd()) {
        const auto text = file.readLine().trimmed();
        if (const auto id = QJsonDocument::fromJson(text).object()["id"].toString(); !id.isEmpty()) bodies[id] = text;
    }

    QMainWindow window;
    window.setWindowTitle("Navigator");
    auto* figure = new Figure;
    auto* scroll = new QScrollArea;
    scroll->setWidget(figure);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setAlignment(Qt::AlignCenter);
    window.setCentralWidget(scroll);
    auto* bar = window.statusBar();

    QTemporaryDir folder;
    QProcess drawing;
    QString wanted, current; // the body at the left: that was asked for, and that shows
    const auto draw = [&] {
        QStringList arguments{options.value("navigator"), options.value("system"), "--draw", folder.filePath("figure"), "--mode", "dark", "--map", folder.filePath("map")};
        if (!wanted.isEmpty()) arguments << "--at" << wanted;
        current = wanted;
        drawing.start("python3", arguments);
    };
    QObject::connect(&drawing, &QProcess::errorOccurred, &window, [&](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) bar->showMessage("The figure needs python3: " + drawing.errorString());
    });
    QObject::connect(&drawing, &QProcess::finished, &window, [&](int code) {
        if (current != wanted) return draw(); // another click came meanwhile
        if (code) return bar->showMessage(QString::fromUtf8(drawing.readAllStandardError()).trimmed().section('\n', -1));
        QFile map(folder.filePath("map"));
        if (!map.open(QIODevice::ReadOnly) || !figure->picture.load(folder.filePath("figure-dark.png"))) return bar->showMessage("The figure cannot be read.");
        figure->places = QJsonDocument::fromJson(map.readAll()).object()["places"].toArray();
        figure->resize(figure->picture.size());
        figure->update();
        if (!window.isMaximized() && !window.isFullScreen()) window.resize(window.size().expandedTo(figure->size() + QSize(0, bar->height())));
        bar->clearMessage();
    });
    const auto show = [&](const QString& id) {
        wanted = id;
        if (drawing.state() == QProcess::NotRunning) draw();
    };
    figure->chosen = [&](const QString& id) {
        if (id != wanted) show(id);
    };

    QJsonObject ray; // what its side has said last
    const auto send = [&](const QJsonArray& command) {
        printf("%s\n", QJsonDocument(QJsonObject{{"ray", command}}).toJson(QJsonDocument::Compact).constData()), fflush(stdout);
        bar->showMessage(ray["running"].toBool() ? "Ray goes there." : "Ray starts, and goes there.", 8000);
    };
    figure->asked = [&](const QString& id, QPoint at) {
        QMenu menu(&window);
        menu.addSection(id);
        const auto no = [&](const QString& text) { menu.addAction(text)->setEnabled(false); };
        if (id == shown) {
            auto* there = menu.addMenu("Go there");
            for (const auto& v : ray["viewpoints"].toArray())
                there->addAction(v.toString(), [&send, name = v.toString()] { send({"viewpoint", name}); });
            there->addAction("where the scene starts", [&] { send({"viewpoint", "home"}); });
        } else
            no(shown.isEmpty() ? "Go there: Ray shows none of these bodies" : "Go there: Ray shows only " + shown + " so far");
        no("Standpoint map: not made for a generated body yet");
        const auto text = bodies.find(id);
        if (text == bodies.end()) no("Copy: the file has no line for it");
        else menu.addAction("Copy its data", [&] { QApplication::clipboard()->setText(QString::fromUtf8(text->second)); });
        menu.exec(at);
    };

    QByteArray pending;
    QSocketNotifier parent(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&parent, &QSocketNotifier::activated, &window, [&] {
        char bytes[4096];
        const auto n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0) return parent.setEnabled(false);
        pending.append(bytes, n);
        for (int end; (end = int(pending.indexOf('\n'))) >= 0;) {
            const auto o = QJsonDocument::fromJson(pending.left(end)).object();
            pending.remove(0, end + 1);
            if (o.contains("running")) {
                if (ray["running"].toBool() && !o["running"].toBool()) bar->showMessage("Ray has ended. Go there starts it again.");
                ray = o;
            }
            if (const auto said = o["said"].toString(); said.startsWith("Rejected")) bar->showMessage(said, 15000);
        }
    });
    show({});
    window.resize(1280, 760);
    window.show();
    return app.exec();
}
