#pragma once
#include "stats.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace stats {

// The line that somebody types, from the bytes that a terminal sends.
class Prompt {
  public:
    // What Tab makes of the line, and names to show if there are several.
    std::function<std::pair<std::string, std::vector<std::string>>(const std::string&)> complete;
    // Returns the lines that Enter ended.
    std::vector<std::string> type(const std::string& bytes);
    std::vector<std::string> offers; // from the last Tab
    // The line with a mark for the cursor, no wider than the terminal.
    std::string show(int width, bool color) const;
    const std::string& text() const { return line; }

  private:
    void key(char final, const std::string& number); // the end of an escape sequence
    void recall(int step);
    std::string line, escape; // escape is a sequence that has only begun
    std::string draft;        // the line that history has covered
    std::vector<std::string> history;
    size_t at = 0, back = 0; // the cursor in bytes, and lines back in history
};

using Keys = std::function<std::vector<std::string>(int width, int height, bool color)>;
// Figures, keys and prompt together, always lower than the terminal.
std::vector<std::string> display(const Figures& f, const Keys& keys, const Prompt* prompt, int width, int height, bool color);

// Standard output as a log, or as a display that stays below what scrolls by.
// A display can have a prompt when somebody types in the same terminal. In the
// background it neither draws nor reads, since the terminal is somebody else's.
class Terminal {
  public:
    static bool possible(); // that a display works here
    static int width();
    explicit Terminal(bool live, bool typing = false);
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    void show(const Figures& f);
    bool listening() const; // to the keyboard, right now
    // The lines typed since. Call it when standard input has something.
    std::vector<std::string> read();
    Keys keys;
    Prompt prompt;

  private:
    void draw();
    void listen();
    bool live, typing;
    Figures last;
};
} // namespace stats
