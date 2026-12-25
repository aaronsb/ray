// Types into the line as somebody would, without a display.
#include "entry.h"
#include <QImage>
#include <cstdio>

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    int bad = 0;
    const auto check = [&](bool good, const char* what) { good ? void() : void((++bad, printf("wrong: %s\n", what))); };
    Entry entry;
    QStringList history{"at p4"}, asked, offered;
    int offers = 0;
    entry.history = &history, entry.escape = [] {};
    entry.ask = [&](const QString& text) { asked << text; };
    entry.offer = [&](const QStringList& names) { offered = names, ++offers; };
    entry.resize(400, 30), entry.show();
    const auto press = [&](int key, const QString& text = {}) {
        QKeyEvent e(QEvent::KeyPress, key, Qt::NoModifier, text);
        QApplication::sendEvent(&entry, &e);
    };
    const auto type = [&](const QString& text) { for (const auto c : text) press(0, c); };
    const auto drawn = [&] { return entry.grab().toImage(); };

    type("set e");
    check(asked.last() == "set e" && entry.rest().isEmpty(), "each change asks, and nothing shows before the answer");
    const auto plain = drawn();
    entry.answer("set e", "set exposure ", {});
    check(entry.rest() == "xposure " && drawn() != plain && !offers, "the only way on does not show");
    type("x");
    check(entry.rest() == "posure ", "the rest goes away while one types it");
    type("p"), entry.answer("set ex", "set exposure ", {});
    check(entry.rest() == "osure ", "an old answer counts");
    press(Qt::Key_Left);
    check(entry.rest().isEmpty(), "the rest shows although the cursor is inside the text");
    press(Qt::Key_Right), press(Qt::Key_Tab, "\t");
    check(entry.text() == "set exposure " && entry.rest().isEmpty() && offers == 1 && offered.isEmpty(), "Tab does not take the rest");
    entry.answer("set exposure ", "set exposure ", {"eye", "camera", "fixed"});
    check(entry.rest().isEmpty() && offers == 1, "names show although nobody pressed Tab");
    press(Qt::Key_Tab, "\t"), entry.answer("set exposure ", "set exposure ", {"eye", "camera", "fixed"});
    check(offers == 2 && offered.size() == 3 && entry.text() == "set exposure ", "Tab does not show what there is");
    type("c"), entry.answer("set exposure c", "set exposure camera", {}), type("x");
    check(entry.rest().isEmpty(), "the rest of another word shows");
    // Tab before the answer waits for it, and not for that to another text.
    entry.clear(), type("un"), press(Qt::Key_Tab, "\t"), entry.answer("u", "undo", {});
    check(entry.text() == "un", "the answer to another text counts");
    entry.answer("un", "undo", {});
    check(entry.text() == "undo", "Tab before the answer is lost");
    entry.clear(), type("s"), press(Qt::Key_Tab, "\t"), type("e"), entry.answer("se", "set ", {});
    check(entry.text() == "se" && entry.rest() == "t ", "an old Tab changes what one types");
    // Enter sends what stands there, and nothing gray.
    QString sent;
    QObject::connect(&entry, &QLineEdit::returnPressed, [&] { sent = entry.text(); });
    press(Qt::Key_Return, "\r");
    check(sent == "se", "Enter takes the gray rest too");
    press(Qt::Key_Up), check(entry.text() == "at p4", "the history does not come back");
    press(Qt::Key_Down), check(entry.text() == "se", "what one was typing does not come back");
    // After a click into the history its keys come here, but those that scroll stay there.
    QWidget past;
    past.installEventFilter(&entry);
    const auto there = [&](int key, const QString& text = {}) {
        QKeyEvent e(QEvent::KeyPress, key, Qt::NoModifier, text);
        QApplication::sendEvent(&past, &e);
    };
    there(Qt::Key_Up), check(entry.text() == "at p4", "Up in the history does not recall");
    there(Qt::Key_PageUp), check(entry.text() == "at p4", "Page Up does not stay with the history");
    // The cursor has the color of whoever gets the keys.
    const auto count = [&](const QColor& of) {
        const auto image = drawn();
        int all = 0;
        for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) all += image.pixelColor(x, y) == of;
        return all;
    };
    entry.cursor = [&] { return QColor(entry.resting ? "#102030" : "#ff6b4a"); };
    check(count("#ff6b4a") > 5, "the cursor has not its color");
    entry.resting = true, check(count("#102030") > 5 && !count("#ff6b4a"), "a cursor without the keys looks as if it had them");
    press(Qt::Key_Escape), check(entry.text().isEmpty() && entry.rest().isEmpty(), "Escape leaves something behind");
    // Ctrl+L empties the view and leaves the line alone, also when a click has gone into the history.
    int tidied = 0;
    entry.tidy = [&] { ++tidied; };
    type("at");
    QKeyEvent clear(QEvent::KeyPress, Qt::Key_L, Qt::ControlModifier, "\f");
    QApplication::sendEvent(&entry, &clear);
    entry.eventFilter(nullptr, &clear);
    check(tidied == 2 && entry.text() == "at", "Ctrl+L does not empty the view, or empties the line");
    printf("%s\n", bad ? "failed" : "The line shows what comes next, and Tab takes it.");
    return bad != 0;
}
