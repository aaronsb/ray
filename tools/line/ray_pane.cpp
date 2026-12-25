#include "ray_pane.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QLabel>
#include <QStringList>
#include <QVBoxLayout>
#include <cstdio>

RayPane::RayPane(const QString& socket) : title(new QLabel("go BODY PLACE shows the ground here.")) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0), column->setSpacing(0);
    title->setMargin(4);
    column->addWidget(title);
    column->addWidget(view.widget(), 1);
    setMinimumSize(320, 240);
    view.onReady = [this] {
        if (std::exchange(loading, false)) {
            fprintf(stderr, "Ray's pane: ready after %.1f s, the window stood still for %.1f s at most\n", since.elapsed() * 1e-3, longest * 1e-3);
            beat.stop();
        }
        work();
    };
    view.onText = [this](const std::string& text) { answer({true, text}); };
    beat.callOnTimeout([this] { longest = std::max(longest, last.restart()); });
    QLocalServer::removeServer(socket);
    if (!server.listen(socket)) title->setText("Nobody can connect: " + server.errorString());
    connect(&server, &QLocalServer::newConnection, this, [this] {
        line = server.nextPendingConnection();
        connect(line, &QLocalSocket::readyRead, this, [this] {
            while (line && line->canReadLine()) waiting.push_back(QJsonDocument::fromJson(line->readLine()).array());
            work();
        });
        // The line has let go of Ray.
        connect(line, &QLocalSocket::disconnected, this, [this, one = line] {
            one->deleteLater();
            waiting.clear(), loading = false, view.close();
            title->setText("go BODY PLACE shows the ground here.");
        });
    });
}

// As Ray itself says it, since the line looks for these words.
void RayPane::answer(const rbc::Answer& a) {
    const auto text = QString::fromStdString(a.text);
    if (line && !text.isEmpty()) line->write(((a.done ? "" : "Rejected scene command: ") + text + "\n").toUtf8());
}

void RayPane::work() {
    while (!waiting.empty() && !loading) {
        const auto args = waiting.front();
        if (args[0] == "scene" && args.size() > 1) {
            waiting.pop_front();
            const auto file = args[1].toString();
            title->setText(QFileInfo(file).completeBaseName());
            longest = 0, since.start(), last.start(), beat.start(10);
            const auto a = view.open(file.toStdString());
            loading = a.done;
            answer(a);
            continue;
        }
        if (!view.ready()) return; // a goto is on its way
        waiting.pop_front();
        QStringList words;
        for (const auto& word : args) words << word.toVariant().toString();
        answer(view.run(words.join(' ').toStdString()));
    }
}
