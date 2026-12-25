#pragma once

// S-expression parser for scene description language
// Minimal implementation: tokenize + recursive descent

#include "../number.h"
#include <string>
#include <vector>
#include <variant>
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace parametric {

// S-expression: either an atom (symbol/number/string) or a list
struct SExp;
using SExpList = std::vector<SExp>;

// Something else stands where a number, a name or a list has to be. Who knows
// the file names it too, see SceneLoader::refuse().
struct Misplaced : std::runtime_error {
    int line; // 0 if no file has it
    std::string text;
    Misplaced(int line, const std::string& text) : std::runtime_error((line ? "Line " + std::to_string(line) + ": " : "") + text), line(line), text(text) {}
};

struct SExp {
    std::variant<std::string, double, SExpList> value;
    int line = 0; // where it begins in its file, from 1, or 0 if no file has it

    // Convenience constructors
    SExp() : value(SExpList{}) {}
    SExp(const std::string& s) : value(s) {}
    SExp(double d) : value(d) {}
    SExp(SExpList list) : value(std::move(list)) {}

    // Type checks
    bool isSymbol() const { return std::holds_alternative<std::string>(value); }
    bool isNumber() const { return std::holds_alternative<double>(value); }
    bool isList() const { return std::holds_alternative<SExpList>(value); }

    // Accessors (throw if wrong type)
    const std::string& asSymbol() const { return as<std::string>(*this, "a name"); }
    double asNumber() const { return as<double>(*this, "a number"); }
    const SExpList& asList() const { return as<SExpList>(*this, "a list in parentheses"); }
    SExpList& asList() { return const_cast<SExpList&>(std::as_const(*this).asList()); }

    // List helpers
    size_t size() const { return isList() ? asList().size() : 0; }
    const SExp& operator[](size_t i) const {
        const auto& list = asList();
        if (i >= list.size()) throw Misplaced(line, "something is missing at the end of " + shown());
        return list[i];
    }

    // Get first element as symbol (common pattern for (op args...))
    const std::string& head() const {
        if (!isList() || asList().empty()) throw Misplaced(line, "expected a form such as (name ...), not " + shown());
        return asList()[0].asSymbol();
    }

    // As a message names it: words and numbers in quotes, lists by their brackets.
    std::string shown() const { return isList() ? plain() : '"' + plain() + '"'; }

private:
    std::string plain() const {
        if (isSymbol()) return std::get<std::string>(value);
        if (isNumber()) {
            std::ostringstream out;
            out << std::get<double>(value);
            return out.str();
        }
        const auto& list = std::get<SExpList>(value);
        return list.empty() ? "()" : "(" + list[0].plain() + (list.size() > 1 ? " ...)" : ")");
    }
    template <class T> static const T& as(const SExp& e, const char* expected) {
        if (const T* found = std::get_if<T>(&e.value)) return *found;
        throw Misplaced(e.line, std::string("expected ") + expected + ", not " + e.shown());
    }
};

// Tokenizer
enum class TokenType { LParen, RParen, Symbol, Number, String, End };

struct Token {
    TokenType type;
    std::string text;
    double number = 0;
};

class Tokenizer {
public:
    explicit Tokenizer(const std::string& input) : input_(input), pos_(0) {}

    Token next() {
        skipWhitespaceAndComments();

        if (pos_ >= input_.size()) {
            return {TokenType::End, "", 0};
        }

        char c = input_[pos_];

        if (c == '(') {
            pos_++;
            return {TokenType::LParen, "(", 0};
        }
        if (c == ')') {
            pos_++;
            return {TokenType::RParen, ")", 0};
        }
        if (c == '"') {
            return readString();
        }
        if (startsNumber()) return readNumber();
        return readSymbol();
    }

    size_t nextOffset() {
        skipWhitespaceAndComments();
        return pos_;
    }

    // Of the next token. Asked for in the order of the file, it reads it once.
    int nextLine() {
        for (const size_t to = nextOffset(); counted_ < to; ++counted_) line_ += input_[counted_] == '\n';
        return line_;
    }

    Token peek() {
        size_t saved = pos_;
        Token t = next();
        pos_ = saved;
        return t;
    }

private:
    // 5, .5, -5, -.5 and the same with a plus. Without a digit it is a name.
    bool startsNumber() const {
        size_t at = pos_ + (input_[pos_] == '-' || input_[pos_] == '+');
        if (at < input_.size() && input_[at] == '.') ++at;
        return at < input_.size() && isdigit(static_cast<unsigned char>(input_[at]));
    }

    void skipWhitespaceAndComments() {
        while (pos_ < input_.size()) {
            char c = input_[pos_];
            if (isspace(c)) {
                pos_++;
            } else if (c == ';') {
                // Line comment - skip to newline
                while (pos_ < input_.size() && input_[pos_] != '\n') {
                    pos_++;
                }
            } else {
                break;
            }
        }
    }

    Token readString() {
        pos_++; // skip opening quote
        std::string s;
        while (pos_ < input_.size() && input_[pos_] != '"') {
            if (input_[pos_] == '\\' && pos_ + 1 < input_.size()) {
                pos_++;
                char esc = input_[pos_];
                if (esc == 'n') s += '\n';
                else if (esc == 't') s += '\t';
                else s += esc;
            } else {
                s += input_[pos_];
            }
            pos_++;
        }
        if (pos_ == input_.size()) throw std::runtime_error("Unterminated string");
        pos_++;
        return {TokenType::String, s, 0};
    }

    Token readNumber() {
        const size_t start = pos_;
        const auto text = word();
        const auto number = parametric::readNumber(text);
        if (!number) throw Misplaced(int(1 + std::count(input_.begin(), input_.begin() + std::ptrdiff_t(start), '\n')), '"' + text + "\" is no number");
        return {TokenType::Number, text, *number};
    }

    Token readSymbol() { return {TokenType::Symbol, word(), 0}; }

    // Up to the next space, bracket, quote or comment.
    std::string word() {
        const size_t start = pos_;
        while (pos_ < input_.size()) {
            char c = input_[pos_];
            if (isspace(c) || c == '(' || c == ')' || c == '"' || c == ';') {
                break;
            }
            pos_++;
        }
        return input_.substr(start, pos_ - start);
    }

    std::string input_;
    size_t pos_, counted_ = 0;
    int line_ = 1;
};

// Parser
class SExpParser {
public:
    explicit SExpParser(const std::string& input) : tokenizer_(input) {}

    SExp parse() {
        return parseExpr();
    }

    // Parse multiple top-level expressions
    std::vector<SExp> parseAll(std::vector<size_t>* offsets = nullptr) {
        std::vector<SExp> result;
        while (tokenizer_.peek().type != TokenType::End) {
            if (offsets) offsets->push_back(tokenizer_.nextOffset());
            result.push_back(parseExpr());
        }
        return result;
    }

private:
    SExp parseExpr(unsigned depth = 0) {
        if (depth > 128)
            throw std::runtime_error("Expression nesting exceeds 128 levels");
        const int line = tokenizer_.nextLine();
        Token t = tokenizer_.next();
        const auto placed = [line](SExp e) {
            e.line = line;
            return e;
        };

        switch (t.type) {
            case TokenType::LParen: {
                SExpList list;
                while (tokenizer_.peek().type != TokenType::RParen) {
                    if (tokenizer_.peek().type == TokenType::End) {
                        throw std::runtime_error("Unexpected end of input, expected )");
                    }
                    list.push_back(parseExpr(depth + 1));
                }
                tokenizer_.next(); // consume ')'
                return placed(SExp(std::move(list)));
            }
            case TokenType::Number:
                return placed(SExp(t.number));
            case TokenType::String:
            case TokenType::Symbol:
                return placed(SExp(t.text));
            case TokenType::RParen:
                throw std::runtime_error("Unexpected )");
            case TokenType::End:
                throw std::runtime_error("Unexpected end of input");
        }
        return SExp();
    }

    Tokenizer tokenizer_;
};

// Convenience function
inline std::vector<SExp> parseSExp(const std::string& input) {
    return SExpParser(input).parseAll();
}

} // namespace parametric
