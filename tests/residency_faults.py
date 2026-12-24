#!/usr/bin/env python3
"""Plants mistakes in the residency table and reports who finds them.

Usage: tests/residency_faults.py <build folder> <empty folder to work in> [start of names]

Each mistake is planted alone, and the test is the one written for the correct
version. Mistakes with threads show by chance, so their tests run several times.
Those with the numbers 1 to 5 were written down before the code. Commit ac7f848
plants them in the Rust version as well.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
build, work = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
work.mkdir(parents=True, exist_ok=True)
cpp = (root / "src/residency/residency.cpp").read_text().replace('#include "residency.h"', f'#include "{root}/src/residency/residency.h"')
test = (root / "tests/residency.cpp").read_text().replace('#include "residency_calls.h"', f'#include "{root}/tests/residency_calls.h"').replace('#include "../src/', f'#include "{root}/src/')

MARK_CPP = """        const auto mark = [&](uint32_t from, uint32_t to) {
            for (uint32_t k = from; k < to; ++k) {
                const uint32_t i = placeOf(wants[k].at);
                if (i == none || entries[i].key != wants[k].key) continue;
                touch(i);
                entries[i].rank = std::max(entries[i].rank, sane(wants[k].rank));
            }
        };
        std::thread one(mark, 0, count / 2), two(mark, count / 2, count);
        one.join(), two.join();
"""
DIRECT = """static void makers() {
    const ResApi& a = *api();
    const ResSetup setup{500, 0, {200}, 40000, 0};
    ResTable* t = a.create(&setup);
    std::mutex lock;
    std::vector<ResOrder> jobs, orders(500);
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
                a.made(t, o.at, o.bytes, o.units); // not from the thread that calls the table
            }
        });
    for (uint64_t now = 1; now <= 2000; ++now) {
        a.begin(t, now, now - 1);
        std::vector<ResWant> wants;
        for (uint64_t k = 0; k < 100; ++k) wants.push_back(wish(1 + now / 3 + k, float(k)));
        a.want(t, wants.data(), 100);
        const uint32_t n = a.plan(t, 20, 50, orders.data(), 500);
        std::lock_guard hold(lock);
        for (uint32_t k = 0; k < n; ++k) if (orders[k].what == RES_MAKE) jobs.push_back(orders[k]);
    }
    { std::lock_guard hold(lock); stop = true; }
    for (auto& th : threads) th.join();
    if (a.totals(t).making) fail("tiles are lost between threads");
    a.destroy(t);
}

// ---- Flights"""

# Name, changes to the table, change to the test.
faults = [
    ("0  nothing planted", [], None),
    ("1a entry used after a drop, by reference",
     [("        give(i, handle(i), RES_FORGET);\n        forget(i);", "        auto& e = entries[i];\n        forget(i);\n        orders[given++] = {e.key, {number << placeBits | i, e.version}, RES_FORGET, e.pool, e.bytes, e.units};")], None),
    ("1b entry used after a drop, by index",
     [("        give(i, handle(i), RES_FORGET);\n        forget(i);", "        forget(i);\n        give(i, handle(i), RES_FORGET);")], None),
    ("1c version not checked in made",
     [("        const uint32_t i = placeOf(at);\n        if (i == none || entries[i].state != State::Making) return false;", "        const uint32_t i = at.place & placeMask;\n        if (entries[i].state != State::Making) return false;")], None),
    ("2  place reused while a frame reads it", [("left[leftFirst].frame <= done", "left[leftFirst].frame < now")], None),
    ("3a two threads inside write one table",
     [("        uint32_t lost = 0, wrong = 0;\n", MARK_CPP + "        uint32_t lost = 0, wrong = 0;\n"), ("#include <new>", "#include <new>\n#include <thread>")], None),
    ("3b two threads of the caller call made", [], DIRECT),
    ("4a slot of the hash table taken for an entry", [("if (entries[slots[s]].key == key) return slots[s];", "if (entries[slots[s]].key == key) return s;")], None),
    ("4b handle of another table accepted", [("|| at.place >> placeBits != number ", "")], None),
    ("5a version of 8 bits",
     [("    uint32_t version = 0;", "    uint8_t version = 0;"), ("entries[i].version = s.first ? s.first : 1", "entries[i].version = 1"), ("        ++e.version;", "        if (!++e.version) e.version = 1;")], None),
    ("5b version of 32 bits begins again", [("        ++e.version;", "        if (!++e.version) e.version = 1;")], None),
    ("6  tiles of all pools make room for one", [("e.state == State::Video && e.pool == own", "e.state == State::Video && own < RES_POOLS")], None),
    ("7  sending at the start does not count as use", [("e.early = asked != now;", "e.early = false;")], None),
    ("8  tiles are dropped in vain", [("                p.tooMuch = units;\n", "                p.tooMuch = units;\n                for (const auto& turn : picked) if (entries[turn.place].state == State::Video && given + 3 <= room) dropVideo(turn.place);\n")], None),
]

qt = subprocess.run(["pkg-config", "--cflags", "Qt6Gui"], capture_output=True, text=True).stdout.split()
libs = [str(build / "libray_land.a"), "-lQt6Gui", "-lQt6Core", "-lpthread", "-ldl"]
common = ["-std=c++17", "-O1", "-g", "-march=native", f"-I{root}/src/apps/ray", *qt]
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


def change(text, changes):
    for old, new in changes:
        assert text.count(old) >= 1, old
        text = text.replace(old, new)
    return text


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
        source.write_text(text)
        compiler, options = ways[way]
        made = run([compiler, *common, *options, "-c", str(source), "-o", str(out)])
        assert not made.returncode, made.stderr
        objects[name, way] = out
    return objects[name, way]


print(f"{'mistake':45} found by")
for name, in_table, in_test in faults:
    if len(sys.argv) > 3 and not name.startswith(sys.argv[3]):
        continue
    text, tag = test, "tests"
    if in_test:
        start, end = test.index("static void makers()"), test.index("// ---- Flights")
        text, tag = test[:start] + in_test + test[end + len("// ---- Flights"):], "direct"
    source = work / "planted.cpp"
    source.write_text(change(cpp, in_table))
    checked = run(["g++", *common, "-O3", *warnings, "-c", str(source), "-o", os.devnull])
    assert not checked.returncode, checked.stderr
    if notes := sorted(set(re.findall(r"warning: .*", checked.stderr))):
        print(f"{name:45} compiler: {'; '.join(notes)[:200]}")
    for way, (compiler, options) in ways.items():
        planted, program = work / f"planted-{way}.o", work / f"program-{way}"
        for command in ([compiler, *common, *options, "-c", str(source), "-o", str(planted)],
                        [compiler, *options, str(test_object(tag, text, way)), str(planted), *libs, "-o", str(program)]):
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
