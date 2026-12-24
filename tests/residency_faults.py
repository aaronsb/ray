#!/usr/bin/env python3
"""Plants mistakes in the residency table and the store, and reports who finds them.

Usage: tests/residency_faults.py <build folder> <empty folder to work in> [start of names]

Each mistake is planted alone, and the test is the one written for the correct
version. Mistakes with threads show by chance, so their tests run several times.
Those with the numbers 1 to 5 were written down before the code.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
build, work = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
work.mkdir(parents=True, exist_ok=True)
head = (root / "src/apps/ray/residency.h").read_text()
table = (root / "src/apps/ray/residency.cpp").read_text()
store_head = (root / "src/apps/ray/tile_store.h").read_text()
store = (root / "src/apps/ray/tile_store.cpp").read_text()
test = (root / "tests/residency.cpp").read_text()
store_test = (root / "tests/tile_store.cpp").read_text()
calls = (root / "tests/residency_calls.h").read_text()

MARK = """    const auto mark = [&](size_t from, size_t to) {
        for (size_t k = from; k < to; ++k) {
            const uint32_t i = placeOf(wants[k].at);
            if (i == none || entries[i].key != wants[k].key) continue;
            touch(i);
            entries[i].rank = std::max(entries[i].rank, sane(wants[k].rank));
        }
    };
    std::thread one(mark, 0, count / 2), two(mark, count / 2, count);
    one.join(), two.join();
    uint32_t lost = 0;
"""
DIRECT = """static void makers() {
    Residency t(setup(500, 0, {{{200}}}, 40000));
    std::mutex lock;
    std::vector<Order> jobs, orders;
    bool stop = false;
    std::vector<std::thread> threads;
    for (int k = 0; k < 2; ++k)
        threads.emplace_back([&] {
            for (;;) {
                std::unique_lock hold(lock);
                if (jobs.empty() && stop) return;
                if (jobs.empty()) { hold.unlock(); std::this_thread::yield(); continue; }
                const auto o = jobs.back();
                jobs.pop_back();
                hold.unlock();
                t.made(o.at, o.bytes, o.units); // not from the thread that calls the table
            }
        });
    for (uint64_t now = 1; now <= 2000; ++now) {
        t.begin(now, now - 1);
        std::vector<Want> wants;
        for (uint64_t k = 0; k < 100; ++k) wants.push_back(wish(1 + now / 3 + k, float(k)));
        t.want(wants.data(), 100);
        orders.clear(), t.plan(20, 50, orders, 500);
        std::lock_guard hold(lock);
        for (const auto& o : orders) if (o.what == What::Make) jobs.push_back(o);
    }
    { std::lock_guard hold(lock); stop = true; }
    for (auto& th : threads) th.join();
    if (t.totals().making) fail("tiles are lost between threads");
}

// ---- Flights"""

# Name, changes to the table, change to the test.
DROP = "    give(i, handle(i), What::Forget);\n    forget(i);"
faults = [
    ("0  nothing planted", [], None),
    ("1a entry used after a drop, by reference",
     [(DROP, "    auto& e = entries[i];\n    forget(i);\n    out->push_back({e.key, {number << 24 | i, e.version}, What::Forget, e.pool, e.bytes, e.units});")], None),
    ("1b entry used after a drop, by index", [(DROP, "    forget(i);\n    give(i, handle(i), What::Forget);")], None),
    ("1c version not checked in made",
     [("    const uint32_t i = placeOf(at);\n    if (i == none || entries[i].state != State::Making) return false;", "    const uint32_t i = at.index();\n    if (entries[i].state != State::Making) return false;")], None),
    ("2  place reused while a frame reads it", [("left[leftFirst].frame <= done", "left[leftFirst].frame < now")], None),
    ("3a two threads inside write one table", [("    uint32_t lost = 0;\n", MARK), ("#include <cfloat>", "#include <cfloat>\n#include <thread>")], None),
    ("3b two threads of the caller call made", [], DIRECT),
    ("4a slot of the hash table taken for an entry", [("if (entries[buckets[s]].key == key) return buckets[s];", "if (entries[buckets[s]].key == key) return s;")], None),
    ("4b handle of another table accepted", [("|| at.place >> 24 != number ", "")], None),
    ("5a version of 8 bits", [("        uint32_t version = 0;\n        uint32_t used", "        uint8_t version = 0;\n        uint32_t used"), ("entries[i].version = std::max(1u, s.first)", "entries[i].version = 1"),
                              ("    ++e.version;", "    if (!++e.version) e.version = 1;")], None),
    ("5b version of 32 bits begins again", [("    ++e.version;", "    if (!++e.version) e.version = 1;")], None),
    ("6  sending at the start does not count as use", [("e.state = State::Video, e.read = now, --sends;", "e.state = State::Video, --sends;")], None),
    ("7  tiles are dropped in vain", [("            p.tooMuch = e.units;\n", "            p.tooMuch = e.units;\n            for (const uint32_t i : picked) if (entries[i].state == State::Video && out->size() + 3 <= most) dropVideo(i);\n")], None),
    ("8  tile stays in the list of those out of use", [("    if (e.resting) wake(i);\n    e.used = now", "    e.used = now")], None),
    ("9  limit on the number of tiles forgotten", [(" || taken.tiles > p.most.tiles", ""), (" && p.used.tiles + p.claimed.tiles < p.most.tiles", "")], None),
    ("10 early tile keeps its place against a wanted one", [("(e.early || (clearly > 0 && !e.held))", "clearly > 0 && !e.held")], None),
    ("11 early tile is served before wanted ones", [(" | uint32_t(e.early) << 31, i}); // early ones last", ", i});")], None),
    ("12 early tile takes room where a wanted one waits", [("    if (e.early && (p.tooMuch != ~uint64_t(0) || p.claimed.units)) return Room::No; // a wanted one still waits for room here\n", "")], None),
    ("13 early tile holds its parent", [("        if (early) continue;\n", "")], None),
    ("14 early tile is made beyond the limit", [("            if (e.early && system + e.bytes > systemMost) continue;\n", "")], None),
    ("15 asking early after the view takes a tile from it", [("        if (early && !e.early) continue; // the view wants it too\n", "        e.early = early;\n")], None),
    ("16 a frame counts as a reader of an early tile", [("    if (!early) {\n        e.read = now;", "    e.read = now;\n    if (!early) {")], None),
    # In the store, found by tests/tile_store.cpp.
    ("17 early tiles count toward the demand", [("    for (const auto* t : asked)\n        if (t->made) demand[t->pool] += t->needs;", "    for (auto* list : {&asked, &early})\n        for (const auto* t : *list)\n            if (t->made) demand[t->pool] += t->needs;")], "store"),
    ("18 threads make an early tile first", [("return x != y ? x : a->urgency", "return a->urgency"), ("        const bool x = a->early.load(std::memory_order_relaxed), y = b->early.load(std::memory_order_relaxed);\n", "")], "store"),
    ("19 a picture waits for early tiles", [("    early.push_back(&t);\n    return true;", "    early.push_back(&t), asked.push_back(&t);\n    return true;")], "store"),
    ("20 early tiles take all threads", [("foresight < farsighted ||", "true ||")], "store"),
    ("21 no thread hears that a tile is wanted now", [("std::exchange(hurry, false)", "false")], "store"),
    ("22 early tiles count on when they are done", [("            foresight -= early;\n", "")], "store"),
]

qt = subprocess.run(["pkg-config", "--cflags", "Qt6Gui"], capture_output=True, text=True).stdout.split()
libs = [str(build / "libray_land.a"), "-lQt6Gui", "-lQt6Core", "-lpthread", "-ldl"]
common = ["-std=c++17", "-O1", "-g", "-march=native", f"-I{work}", f"-I{root}/src/apps/ray", *qt]
warnings = ["-Wall", "-Wextra", "-Wpedantic", "-Wshadow", "-Wconversion"]
# Compiler and its options.
ways = {
    "test": ("g++", ["-O3"]),
    "debug": ("g++", ["-O0", "-D_GLIBCXX_ASSERTIONS"]),
    "address": ("clang++", ["-fsanitize=address,undefined,implicit-conversion", "-fno-sanitize-recover=all"]),
    "thread": ("clang++", ["-fsanitize=thread"]),
}
env = {**os.environ, "TSAN_OPTIONS": "halt_on_error=1", "ASAN_OPTIONS": "detect_leaks=0"}


def run(command, **more):
    return subprocess.run(command, capture_output=True, text=True, env=env, **more)


def plant(changes):
    """Writes the table with these changes, in either of its files."""
    files = ("residency.h", "planted.cpp", "tile_store.h", "store.cpp")
    texts = [head, table, store_head, store]
    for old, new in changes:
        assert sum(t.count(old) for t in texts) == 1, old
        texts = [t.replace(old, new) for t in texts]
    for name, text in zip(files, texts):
        (work / name).write_text(text)


def said(result):
    """The first line that says what is wrong."""
    text = result.stdout + result.stderr
    for pattern in (r"FAILED: .*", r"SUMMARY: .*", r"runtime error: .*", r"Assertion .*"):
        if found := re.search(pattern, text):
            return re.sub(r"\s+", " ", found[0].replace(str(work), "").replace(str(root), ""))[:120]
    return f"exit {result.returncode}" if result.returncode else ""


objects = {}


def test_object(name, text, way):
    if (name, way) not in objects:
        source, out = work / f"{name}.cpp", work / f"{name}-{way}.o"
        source.write_text(text.replace('#include "../src/', f'#include "{root}/src/'))
        (work / "residency_calls.h").write_text(calls.replace("../src/apps/ray/residency.h", "residency.h"))
        compiler, options = ways[way]
        made = run([compiler, *common, *options, "-c", str(source), "-o", str(out)])
        assert not made.returncode, made.stderr
        objects[name, way] = out
    return objects[name, way]


print(f"{'mistake':45} found by")
for name, in_table, in_test in faults:
    if len(sys.argv) > 3 and not name.startswith(sys.argv[3]):
        continue
    text = store_test if in_test == "store" else test
    if in_test and in_test != "store":
        start, end = test.index("static void makers()"), test.index("// ---- Flights")
        text = test[:start] + in_test + test[end + len("// ---- Flights"):]
    plant(in_table)
    source = work / "planted.cpp"
    checked = run(["g++", *common, "-O3", *warnings, "-c", str(source), "-o", os.devnull])
    assert not checked.returncode, checked.stderr
    if notes := sorted(set(re.findall(r"warning: .*", checked.stderr))):
        print(f"{name:45} compiler: {'; '.join(notes)[:200]}")
    for way, (compiler, options) in ways.items():
        planted, program = work / f"planted-{way}.o", work / f"program-{way}"
        held, more = work / f"store-{way}.o", []
        if in_test == "store":
            more = [str(held)]
        for command in ([compiler, *common, *options, "-c", str(source), "-o", str(planted)],
                        *([[compiler, *common, *options, "-c", str(work / "store.cpp"), "-o", str(held)]] if more else []),
                        [compiler, *options, str(test_object(name[:2].strip(), text, way)), str(planted), *more, *libs, "-o", str(program)]):
            made = run(command)
            assert not made.returncode, made.stderr
        found = []
        for _ in range({"3a": 3, "3b": 10}.get(name[:2], 1)):
            try:
                found.append(said(run([str(program)], timeout=60)))
            except subprocess.TimeoutExpired:
                found.append("does not end")
        seen = [f for f in found if f]
        often = f"{len(seen)} of {len(found)} runs: " if len(found) > 1 else ""
        print(f"{name:45} {way}: {often}{seen[0] if seen else '-'}", flush=True)
