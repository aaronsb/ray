#pragma once
#include <QStringList>
#include <algorithm>
#include <utility>
#include <vector>

// Names like a mistyped one, the most similar first, then the shortest. A
// name counts when it holds the word, or when few letters differ.
inline QStringList closest(const QString& typed, const QStringList& names, int most = 5) {
    const QString word = typed.toLower();
    std::vector<std::pair<int, QString>> found;
    for (const auto& name : names) {
        const QString other = name.toLower();
        std::vector<int> above(size_t(other.size()) + 1), row = above, before = above;
        for (size_t j = 0; j < row.size(); ++j) row[j] = int(j);
        for (int i = 1; i <= word.size(); ++i) {
            before = std::exchange(above, row);
            row[0] = i;
            for (int j = 1; j <= other.size(); ++j) {
                row[j] = std::min({above[j] + 1, row[j - 1] + 1, above[j - 1] + (word[i - 1] != other[j - 1])});
                if (i > 1 && j > 1 && word[i - 1] == other[j - 2] && word[i - 2] == other[j - 1])
                    row[j] = std::min(row[j], before[j - 2] + 1); // two letters in the wrong order
            }
        }
        const bool holds = word.size() > 2 && other.contains(word);
        if (holds || row.back() <= std::max(1, int(word.size()) / 3)) found.push_back({holds ? 0 : row.back(), name});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return std::pair(a.first, a.second.size()) < std::pair(b.first, b.second.size()); });
    QStringList result;
    for (const auto& [distance, name] : found)
        if (result.size() < most && !result.contains(name)) result.append(name);
    return result;
}
