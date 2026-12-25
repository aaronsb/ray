#include "panel.h"
#include <algorithm>

namespace parametric {
namespace {
struct List { std::vector<PanelSource> all{navigatorPanel()}; bool closed = false; };
List& list() { static List list; return list; }
} // namespace

const std::vector<PanelSource>& panels() { return list().closed = true, list().all; }

std::string addPanel(PanelSource source) {
    auto& [all, closed] = list();
    if (closed) return "The panel " + source.id + " came too late. The windows are made already.";
    if (source.id.empty() || !source.at) return "A panel needs an id and something to show.";
    if (std::any_of(all.begin(), all.end(), [&](const auto& p) { return p.id == source.id; })) return "There is a panel " + source.id + " already.";
    return all.push_back(std::move(source)), std::string();
}

} // namespace parametric
