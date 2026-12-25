// The smallest program around Ray's library: it shows a scene and takes command
// lines on standard input, "quit" among them.
#include <rbc/rbc.h>
#include <QApplication>
#include <QLabel>
#include <QSocketNotifier>
#include <QVBoxLayout>
#include <QWidget>
#include <deque>
#include <unistd.h>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QWidget window;
    auto* column = new QVBoxLayout(&window);
    auto* line = new QLabel("A program of its own, with Ray inside");
    rbc::View view;
    column->addWidget(line);
    column->addWidget(view.widget(), 1);

    std::deque<std::string> waiting;
    std::string typed;
    const auto work = [&] {
        while (!waiting.empty() && view.ready()) {
            const auto next = waiting.front();
            waiting.pop_front();
            if (next == "quit") return app.quit();
            const auto [done, text] = view.run(next);
            printf("%s: %s%s%s\n", next.c_str(), done ? "done" : "no", text.empty() ? "" : ", ", text.c_str());
            fflush(stdout);
            line->setText(QString::fromStdString(next + ": " + (done ? "done" : text)));
        }
    };
    view.onReady = work;
    view.onText = [&](const std::string& text) { line->setText(QString::fromStdString(text)); };
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, &app, [&] {
        char bytes[4096];
        const auto n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0) return input.setEnabled(false);
        typed.append(bytes, size_t(n));
        for (size_t end; (end = typed.find('\n')) != std::string::npos; typed.erase(0, end + 1)) waiting.push_back(typed.substr(0, end));
        work();
    });
    const auto [shown, why] = view.open(argc > 1 ? argv[1] : RBC_FIRST_SCENE);
    if (!shown) return fprintf(stderr, "%s\n", why.c_str()), 2;
    window.resize(1000, 700);
    window.show();
    return app.exec();
}
