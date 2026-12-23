#pragma once
// Remembers what a lamp does from a place. See docs/adr/ADR-014 and
// shaders/includes/field/memory.glsl.
#include "light_field.h"
#include "transform.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

// Decides which places to remember and how to mix them. Knows nothing of
// Vulkan: it hands out copies between system memory and the pool.
class LightMemory {
  public:
    using Vec = parametric::Vec3;
    static constexpr uint32_t poolSlots = 128, maxLamps = 64, none = UINT32_MAX;
    static constexpr size_t stateBytes = LightField::capacity * 8;

    struct Source {
        uint32_t id; // the same lamp keeps its number
        Vec at;
        float strength[3];
    };
    // One lamp as the shader reads it.
    struct Mix {
        float strength[4]{};
        uint32_t slot[4]{none, none, none, none};
        float weight[4]{};
    };
    static_assert(sizeof(Mix) == 48);
    struct Move {
        uint32_t state, slot;
    };
    struct Frame {
        std::vector<Mix> lamps;
        std::vector<Move> stores, loads; // pool to system memory, then back
        std::vector<uint32_t> clears;    // slots for places never seen before
    };

    // Fewer slots than the pool has room for leave more to system memory. A
    // new place takes over the one unused for longest once all are taken.
    LightMemory(float spacing, uint32_t capacity, uint32_t slots = poolSlots)
        : m_spacing(spacing), m_capacity(capacity), m_pool(std::min(slots, poolSlots)) {}

    size_t places() const { return m_states.size(); }
    size_t capacity() const { return m_capacity; }
    size_t poolSize() const { return m_pool.size(); }
    void limit(uint32_t capacity) { m_capacity = capacity; }
    std::array<float, 4> placeOf(uint32_t slot) const {
        if (slot >= m_pool.size()) return {};
        const uint32_t state = m_pool[slot].state;
        if (state == none) return {};
        const Vec& p = m_states[state].at;
        return {p.x, p.y, p.z, 0};
    }
    void forget() {
        m_states.clear();
        m_cells.clear();
        m_last.clear();
        std::fill(m_pool.begin(), m_pool.end(), Slot{});
    }

    Frame advance(const std::vector<Source>& lamps, double seconds) {
        Frame out;
        ++m_frame;
        std::map<uint32_t, Vec> now;
        // Every lamp comes first. Looks ahead only get the room that is left.
        std::vector<Choice> choices;
        for (const auto& lamp : lamps) {
            if (choices.size() == maxLamps) break;
            now[lamp.id] = lamp.at;
            cover(lamp.at);
            choices.push_back(choose(lamp.at));
            for (uint32_t i = 0; i < choices.back().count; ++i) m_states[choices.back().state[i]].used = m_frame;
        }
        out.lamps.resize(choices.size());
        // The pool may be too small for all places of many lamps. Each lamp
        // gets its nearest place before any gets a second one.
        for (uint32_t i = 0; i < 4; ++i)
            for (size_t l = 0; l < choices.size(); ++l) take(choices[l], i, out.lamps[l], out);
        for (size_t l = 0; l < choices.size(); ++l) {
            auto& mix = out.lamps[l];
            std::copy_n(lamps[l].strength, 3, mix.strength);
            if (mix.slot[0] != none && mix.weight[0] + mix.weight[1] + mix.weight[2] + mix.weight[3] <= 0) mix.weight[0] = 1;
        }
        for (const auto& lamp : lamps) {
            // Look where the lamp is heading, so that its next places are
            // known by the time it arrives.
            Vec speed(0, 0, 0);
            if (const auto last = m_last.find(lamp.id); last != m_last.end() && seconds > 0)
                speed = (lamp.at - last->second) * float(1 / seconds);
            const float pace = speed.length();
            const int ahead = pace > .01f && pace < 50 * m_spacing ? 3 : 0;
            for (int step = 1; step <= ahead && out.lamps.size() < maxLamps; ++step) {
                const Vec at = lamp.at + speed * (std::min(.6f, 2 * m_spacing / std::max(pace, .01f)) * step / 3.f);
                cover(at);
                const auto choice = choose(at);
                Mix mix;
                for (uint32_t i = 0; i < 4; ++i) take(choice, i, mix, out);
                std::fill_n(mix.weight, 4, 0.f); // only fetch and measure
                out.lamps.push_back(mix);
            }
        }
        m_last = std::move(now);
        return out;
    }

    // Weights that add up to one and place the lamp where it is, as far as
    // the places allow: a least-squares fit that fades out with distance.
    static std::array<float, 4> weigh(const Vec& at, const std::array<Vec, 4>& places, int count, float reach) {
        double m[4][5]{};
        std::array<std::array<double, 4>, 4> rows{};
        std::array<double, 4> fade{};
        for (int i = 0; i < count; ++i) {
            const Vec d = (places[i] - at) * (1 / reach);
            const double left = std::max(0., 1. - d.length());
            fade[i] = left * left + 1e-6;
            rows[i] = {1, d.x, d.y, d.z};
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) m[r][c] += fade[i] * rows[i][r] * rows[i][c];
        }
        for (int r = 1; r < 4; ++r) m[r][r] += .01;
        m[0][4] = 1;
        for (int c = 0; c < 4; ++c) { // eliminate, the matrix is positive definite
            for (int r = 0; r < 4; ++r) {
                if (r == c) continue;
                const double f = m[r][c] / m[c][c];
                for (int k = c; k < 5; ++k) m[r][k] -= f * m[c][k];
            }
        }
        std::array<float, 4> weight{};
        float sum = 0;
        for (int i = 0; i < count; ++i) {
            double w = 0;
            for (int r = 0; r < 4; ++r) w += rows[i][r] * m[r][4] / m[r][r];
            weight[i] = float(std::max(0., w * fade[i]));
            sum += weight[i];
        }
        for (auto& w : weight) w /= std::max(sum, 1e-9f);
        return weight;
    }

  private:
    struct State {
        Vec at;
        uint32_t slot = none;
        bool kept = false; // system memory holds a copy
        uint64_t used = 0;
    };
    struct Slot {
        uint32_t state = none;
        uint64_t used = 0;
    };
    float m_spacing;
    uint32_t m_capacity;
    uint64_t m_frame = 0;
    std::vector<State> m_states;
    std::vector<Slot> m_pool;
    std::map<std::array<int, 3>, std::vector<uint32_t>> m_cells; // places by cell
    std::map<uint32_t, Vec> m_last;

    float reach() const { return 2 * m_spacing; }
    std::array<int, 3> cellOf(const Vec& p) const {
        const float s = 1 / reach();
        return {int(std::floor(p.x * s)), int(std::floor(p.y * s)), int(std::floor(p.z * s))};
    }
    template <class F> void nearby(const Vec& at, F&& visit) const {
        const auto c = cellOf(at);
        for (int x = -1; x <= 1; ++x)
            for (int y = -1; y <= 1; ++y)
                for (int z = -1; z <= 1; ++z)
                    if (const auto found = m_cells.find({c[0] + x, c[1] + y, c[2] + z}); found != m_cells.end())
                        for (uint32_t i : found->second) visit(i, (m_states[i].at - at).length());
    }

    // Remember a new place unless one is close enough already.
    void cover(const Vec& at) {
        float nearest = reach();
        nearby(at, [&](uint32_t, float d) { nearest = std::min(nearest, d); });
        if (nearest < .6f * m_spacing) return;
        auto index = uint32_t(m_states.size());
        if (index < m_capacity) {
            m_states.push_back({at});
        } else {
            const auto oldest = std::min_element(m_states.begin(), m_states.end(),
                                                 [](const State& a, const State& b) { return a.used < b.used; });
            if (oldest == m_states.end() || oldest->used == m_frame) return;
            index = uint32_t(oldest - m_states.begin());
            auto& cell = m_cells[cellOf(oldest->at)];
            cell.erase(std::find(cell.begin(), cell.end(), index));
            if (oldest->slot != none) m_pool[oldest->slot] = {};
            *oldest = {at};
        }
        m_states[index].used = m_frame;
        m_cells[cellOf(at)].push_back(index);
    }

    // The nearest places to a lamp, up to four, and their weights.
    struct Choice {
        uint32_t count = 0;
        std::array<uint32_t, 4> state{};
        std::array<float, 4> weight{};
    };
    Choice choose(const Vec& at) const {
        std::vector<std::pair<float, uint32_t>> found;
        nearby(at, [&](uint32_t i, float d) { if (d < reach()) found.push_back({d, i}); });
        Choice choice;
        choice.count = uint32_t(std::min<size_t>(4, found.size()));
        std::partial_sort(found.begin(), found.begin() + choice.count, found.end());
        std::array<Vec, 4> places;
        for (uint32_t i = 0; i < choice.count; ++i) {
            choice.state[i] = found[i].second;
            places[i] = m_states[found[i].second].at;
        }
        choice.weight = weigh(at, places, int(choice.count), reach());
        return choice;
    }
    void take(const Choice& choice, uint32_t i, Mix& mix, Frame& out) {
        if (i >= choice.count) return;
        mix.slot[i] = fetch(choice.state[i], out);
        mix.weight[i] = mix.slot[i] == none ? 0 : choice.weight[i];
    }

    // Bring a state into the pool, in place of the one unused for longest.
    uint32_t fetch(uint32_t index, Frame& out) {
        auto& state = m_states[index];
        state.used = m_frame;
        if (state.slot == none) {
            const auto oldest = std::min_element(m_pool.begin(), m_pool.end(),
                                                 [](const Slot& a, const Slot& b) { return a.used < b.used; });
            if (oldest->used == m_frame) return none; // all in use this frame
            const auto slot = uint32_t(oldest - m_pool.begin());
            if (oldest->state != none) {
                auto& old = m_states[oldest->state];
                out.stores.push_back({oldest->state, slot});
                old.kept = true;
                old.slot = none;
            }
            oldest->state = index;
            state.slot = slot;
            if (state.kept) out.loads.push_back({index, slot});
            else out.clears.push_back(slot);
        }
        m_pool[state.slot].used = m_frame;
        return state.slot;
    }
};
