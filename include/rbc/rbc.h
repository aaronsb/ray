#pragma once
#include <functional>
#include <memory>
#include <string>

class QWidget;

// Ray's Bouncy Castle as a part of another Qt program: a widget that shows a
// scene and takes the commands that ray itself takes, see docs/library.md.
namespace rbc {

struct Answer {
    bool done;        // or not, and then the text says why
    std::string text; // often empty
};

// Needs a QApplication, which has to live longer. Everything happens in its
// thread.
class View {
  public:
    explicit View(QWidget* parent = nullptr);
    ~View();
    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // To be placed anywhere. It goes with this object. If a parent deletes it
    // earlier, nothing can be shown any more.
    QWidget* widget() const;

    // Shows a scene in place of the one before. Ray needs some frames until it
    // takes commands, see ready().
    Answer open(const std::string& file);
    // The same from text. Names of other files in it count from the folder.
    Answer show(const std::string& scene, const std::string& folder);
    void close();

    // A command line, such as "exposure 1", "walk on" or "goto ...".
    Answer run(const std::string& line);

    // Whether run() can work: a scene shows, and no goto is on its way.
    bool ready() const;
    std::function<void()> onReady;
    // What Ray says without having been asked, for example after a key.
    std::function<void(const std::string&)> onText;

  private:
    struct Inside;
    std::unique_ptr<Inside> inside;
};

} // namespace rbc
