#!/usr/bin/env python3
"""Plants mistakes in both versions of the residency table and reports who finds them.

Usage: tests/residency_faults.py <build folder with RAY_RUST_TRIAL=ON> <empty folder to work in> [start of names]

The mistakes were written down before the code. Each is planted alone. The test is
the one written for the correct version. Mistakes with threads show by chance, so
their tests run several times. RUSTC_BOOTSTRAP lets a stable rustc
use its sanitizers, which are not a stable feature yet.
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
rust = (root / "src/residency/residency.rs").read_text()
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
MARK_RUST = """        let half = wants.len() / 2;
        let mut mark = |part: &[Want]| {
            for w in part {
                if let Some(i) = self.place_of(w.at).filter(|&i| self.entries[i].key == w.key) {
                    self.touch(i);
                    self.entries[i].rank = self.entries[i].rank.max(sane(w.rank));
                }
            }
        };
        std::thread::scope(|s| {
            s.spawn(|| mark(&wants[..half]));
            s.spawn(|| mark(&wants[half..]));
        });
"""
DIRECT = """static void makers() {
    const ResApi& a = *api();
    const ResSetup setup{500, 0, 20000, 40000, 0};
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
                a.made(t, o.at, o.size); // not from the thread that calls the table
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

# Name, changes to C++, changes to Rust, change to the test.
faults = [
    ("0  nothing planted", [], [], None),
    ("1a entry used after a drop, by reference",
     [("        give(i, handle(i), RES_FORGET);\n        forget(i);", "        auto& e = entries[i];\n        forget(i);\n        orders[given++] = {e.key, {number << placeBits | i, e.version}, RES_FORGET, e.size};")],
     [("        out.give(self.entries[i].key, self.handle(i), What::Forget, self.entries[i].size);\n        self.forget(i);", "        let e = &mut self.entries[i];\n        self.forget(i);\n        out.give(e.key, Handle { place: self.number << PLACE_BITS | i as u32, version: e.version }, What::Forget, e.size);")], None),
    ("1b entry used after a drop, by index",
     [("        give(i, handle(i), RES_FORGET);\n        forget(i);", "        forget(i);\n        give(i, handle(i), RES_FORGET);")],
     [("        out.give(self.entries[i].key, self.handle(i), What::Forget, self.entries[i].size);\n        self.forget(i);", "        self.forget(i);\n        out.give(self.entries[i].key, self.handle(i), What::Forget, self.entries[i].size);")], None),
    ("1c version not checked in made",
     [("        const uint32_t i = placeOf(at);\n        if (i == none || entries[i].state != State::Making) return false;", "        const uint32_t i = at.place & placeMask;\n        if (entries[i].state != State::Making) return false;")],
     [("let Some(i) = self.place_of(at).filter(|&i| self.entries[i].state == State::Making) else {", "let Some(i) = Some((at.place & PLACE_MASK) as usize).filter(|&i| self.entries[i].state == State::Making) else {")], None),
    ("2  place reused while a frame reads it",
     [("left[leftFirst].frame <= done", "left[leftFirst].frame < now")],
     [("if frame > self.done {\n                break;", "if frame >= self.now {\n                break;")], None),
    ("3a two threads inside write one table",
     [("        uint32_t lost = 0;\n", MARK_CPP + "        uint32_t lost = 0;\n"), ("#include <new>", "#include <new>\n#include <thread>")],
     [("        let mut lost = 0;\n", MARK_RUST + "        let mut lost = 0;\n")], None),
    ("3b two threads of the caller call made", [], [], DIRECT),
    ("4a slot of the hash table taken for an entry",
     [("if (entries[slots[s]].key == key) return slots[s];", "if (entries[slots[s]].key == key) return s;")],
     [("            if self.entries[i].key == key {\n                return Some(i);", "            if self.entries[i].key == key {\n                return Some(s);")], None),
    ("4b handle of another table accepted",
     [("|| at.place >> placeBits != number ", "")],
     [(" || at.place >> PLACE_BITS != self.number", "")], None),
    ("5a version of 8 bits",
     [("    uint32_t version = 0;", "    uint8_t version = 0;"), ("entries[i].version = s.first ? s.first : 1", "entries[i].version = 1"), ("        ++e.version;", "        if (!++e.version) e.version = 1;")],
     # Rust orders the fields by size, so the entry shrinks to 32 bytes and its check of the size speaks up first.
     [("const _: () = assert!(size_of::<Entry>() == 40);", ""), ("    version: u32,\n    used", "    version: u8,\n    used"), ("version: if s.first != 0 { s.first } else { 1 }", "version: 1"),
      ("e.version = e.version.wrapping_add(1);", "e.version += 1;\n        if e.version == 0 {\n            e.version = 1;\n        }"),
      ("version: self.entries[i].version }", "version: self.entries[i].version.into() }"), ("e.version == at.version &&", "u32::from(e.version) == at.version &&"),
      ("version: e.version, frame }", "version: e.version.into(), frame }")], None),
    ("5b version of 32 bits begins again",
     [("        ++e.version;", "        if (!++e.version) e.version = 1;")],
     [("e.version = e.version.wrapping_add(1);", "e.version += 1;\n        if e.version == 0 {\n            e.version = 1;\n        }")], None),
]

qt = subprocess.run(["pkg-config", "--cflags", "Qt6Gui"], capture_output=True, text=True).stdout.split()
libs = [str(build / "libray_land.a"), "-lQt6Gui", "-lQt6Core", "-lpthread", "-ldl"]
common = ["-std=c++17", "-O1", "-g", "-march=native", "-DRAY_RUST_TRIAL", f"-I{root}/src/apps/ray", *qt]
warnings = ["-Wall", "-Wextra", "-Wpedantic", "-Wshadow", "-Wconversion"]
rustc = ["rustc", "--edition", "2024", "--crate-type", "staticlib", "--crate-name", "residency_rust", "-C", "target-cpu=native", "-g"]
unstable = ["-Cunsafe-allow-abi-mismatch=sanitizer"]
# Compiler of C++, its options, options of rustc.
ways = {
    "test": ("g++", ["-O3"], ["-C", "opt-level=3", "-C", "panic=abort"]),
    "debug": ("g++", ["-O0", "-D_GLIBCXX_ASSERTIONS"], ["-C", "opt-level=0", "-C", "debug-assertions=on", "-C", "panic=abort"]),
    "address": ("clang++", ["-fsanitize=address,undefined,implicit-conversion", "-fno-sanitize-recover=all"], ["-C", "opt-level=1", "-C", "panic=abort", "-Zsanitizer=address", *unstable]),
    "thread": ("clang++", ["-fsanitize=thread"], ["-C", "opt-level=1", "-C", "panic=abort", "-Zsanitizer=thread", *unstable]),
}
env = {**os.environ, "RUSTC_BOOTSTRAP": "1", "TSAN_OPTIONS": "halt_on_error=1", "ASAN_OPTIONS": "detect_leaks=0"}


def run(command, **more):
    return subprocess.run(command, capture_output=True, text=True, env={**env, **more.pop("env", {})}, **more)


def change(text, changes):
    for old, new in changes:
        assert text.count(old) >= 1, old
        text = text.replace(old, new)
    return text


def said(result):
    """The first line that says what is wrong."""
    text = result.stdout + result.stderr
    for pattern in (r"FAILED: .*", r"SUMMARY: .*", r"runtime error: .*", r"panicked at .*\n.*", r"Assertion .*"):
        if found := re.search(pattern, text):
            return re.sub(r"\s+", " ", found[0].replace(str(work), "").replace(str(root), ""))[:120]
    return f"exit {result.returncode}" if result.returncode else ""


objects = {}


def test_object(name, text, way):
    if (name, way) not in objects:
        source, out = work / f"{name}.cpp", work / f"{name}-{way}.o"
        source.write_text(text)
        compiler, options, _ = ways[way]
        made = run([compiler, *common, *options, "-c", str(source), "-o", str(out)])
        assert not made.returncode, made.stderr
        objects[name, way] = out
    return objects[name, way]


good = {}
for way, (compiler, options, more) in ways.items(): # the other version has to be there too
    (work / "good.cpp").write_text(cpp)
    (work / "good.rs").write_text(rust)
    a, b = work / f"good-{way}.o", work / f"good-{way}.a"
    for command in ([compiler, *common, *options, "-c", str(work / "good.cpp"), "-o", str(a)], [*rustc, *more, "-o", str(b), str(work / "good.rs")]):
        made = run(command)
        assert not made.returncode, made.stderr
    good[way] = (a, b)

print(f"{'mistake':45} {'':5} found by")
for name, in_cpp, in_rust, in_test in faults:
    if len(sys.argv) > 3 and not name.startswith(sys.argv[3]):
        continue
    text, tag = test, "tests"
    if in_test:
        start, end = test.index("static void makers()"), test.index("// ---- Flights")
        text, tag = test[:start] + in_test + test[end + len("// ---- Flights"):], "direct"
    for language in ("C++", "Rust"):
        source = work / ("planted.cpp" if language == "C++" else "planted.rs")
        source.write_text(change(cpp, in_cpp) if language == "C++" else change(rust, in_rust))
        checked = run(["g++", *common, "-O3", *warnings, "-c", str(source), "-o", "/dev/null"]) if language == "C++" else run([*rustc, "-o", str(work / "checked.a"), str(source)])
        notes = sorted(set(re.findall(r"error\[E\d+\]: .*|warning: .*?(?:\[-W[\w-]+\]|$)", checked.stderr)))
        if notes:
            print(f"{name:45} {language:5} compiler: {'; '.join(notes)[:200]}")
        if checked.returncode:
            continue
        for way, (compiler, options, more) in ways.items():
            planted = work / f"planted-{way}{'.o' if language == 'C++' else '.a'}"
            made = run([compiler, *common, *options, "-c", str(source), "-o", str(planted)] if language == "C++" else [*rustc, *more, "-o", str(planted), str(source)])
            assert not made.returncode, made.stderr
            parts = (planted, good[way][1]) if language == "C++" else (good[way][0], planted)
            program = work / f"program-{way}"
            made = run([compiler, *options, str(test_object(tag, text, way)), str(parts[0]), str(parts[1]), *libs, "-o", str(program)])
            assert not made.returncode, made.stderr
            found = []
            for _ in range({"3a": 3, "3b": 10}.get(name[:2], 1)):
                try:
                    found.append(said(run([str(program)], env={"RESIDENCY": "c" if language == "C++" else "r"}, timeout=60)))
                except subprocess.TimeoutExpired:
                    found.append("does not end")
            seen = [f for f in found if f]
            often = f"{len(seen)} of {len(found)} runs: " if len(found) > 1 else ""
            print(f"{name:45} {language:5} {way}: {often}{seen[0] if seen else '-'}", flush=True)
