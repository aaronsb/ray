// Ray's public class where no graphics card is needed: what it answers without a
// scene, with a wrong one, and when somebody else deletes its widget.
#include <rbc/rbc.h>
#include <QApplication>
#include <QWidget>
#include <cstdio>

#define CHECK(expr) \
    do { \
        if (!(expr)) return fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr), 1; \
    } while (0)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const auto says = [](const rbc::Answer& a, const char* part) { return !a.done && a.text.find(part) != std::string::npos; };
    {
        rbc::View view;
        CHECK(view.widget() && !view.ready());
        CHECK(says(view.run("exposure 1"), "No scene"));
        CHECK(says(view.open(""), "Name a scene"));
        CHECK(says(view.open("/no/such.scene"), "/no/such.scene") || says(view.open("/no/such.scene"), "No such file"));
        CHECK(says(view.show("(no-such-thing)", "/"), "no-such-thing"));
        CHECK(!view.ready() && says(view.run("exposure 1"), "No scene"));
        view.close();
        CHECK(view.widget() && !view.ready());
    }
    {
        auto* parent = new QWidget;
        rbc::View view(parent);
        CHECK(!view.open("/no/such.scene").done);
        delete parent;
        CHECK(!view.widget() && says(view.open("/no/such.scene"), "gone") && says(view.run("exposure 1"), "No scene"));
    }
    printf("library ok\n");
}
