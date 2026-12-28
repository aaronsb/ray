"""Read a single Ray process's RAY_LOG_PRESENTATION log."""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import statistics


def summarize(events):
    """Count feedback by request, then intervals by distinct surface updates."""
    events = list(events)
    shown = [e for e in events if e["status"] == "presented"]
    stamps = Counter((e["surface"], e.get("output"), e["clockId"], e["presentedNs"]) for e in shown)
    gaps = []
    previous = None
    # Replies may arrive out of order. A held image, missing report or
    # surface replacement ends the series. Keep gaps across discarded frames.
    for e in sorted(events, key=lambda e: e.get("request", 0)):
        if e.get("kind") != "frame" or e["status"] not in ("presented", "discarded"):
            previous = None
            continue
        if e["status"] == "discarded":
            continue
        surface = e["surface"], e.get("output"), e["clockId"]
        if stamps[(*surface, e["presentedNs"])] > 1:
            previous = None
            continue
        series = surface, e["scene"], e.get("sceneSerial")
        if previous and series == previous[0] and e["recordedFrame"] > previous[1]:
            elapsed = e["presentedNs"] - previous[2]
            if elapsed > 0:
                gaps.append(elapsed / 1e6)
        previous = series, e["recordedFrame"], e["presentedNs"]
    result = dict(status=Counter(e["status"] for e in events),
                  unsupported=sorted({e["reason"] for e in events if e["status"] == "unsupported"}),
                  presentedByKind=Counter(e["kind"] for e in shown),
                  ambiguousRequests=sum(n for n in stamps.values() if n > 1),
                  intervals=len(gaps))
    if gaps:
        result["surfaceIntervalMs"] = dict(median=statistics.median(gaps),
                                            p95=sorted(gaps)[math.ceil(.95 * len(gaps)) - 1],
                                            maximum=max(gaps))
    return result


def motion(events, lines):
    """Join a single process by scene incarnation and submitted frame number."""
    events = list(events)
    def stamp(e):
        return e["surface"], e.get("output"), e["clockId"], e["presentedNs"]

    stamps = Counter(stamp(e) for e in events if e["status"] == "presented")
    feedback = {(e["sceneSerial"], e["recordedFrame"]): e for e in events
                if e.get("kind") == "frame" and "sceneSerial" in e}
    gpu, draw, batches = {}, {}, {}
    origin = "accepted pointer"
    no_turn = 0
    for line in lines:
        if line.startswith("pointer frame "):
            # A reversal can sum to zero within one batch.
            parts = line.split()
            if len(parts) >= 7 and parts[3] == "events" and parts[5:7] == ["turns", "0"]:
                no_turn += int(parts[4])
        if line.startswith("motion-probe synthetic backend "):
            origin = line.strip()
        if not line.startswith("frame "):
            continue
        fields = line.rsplit("|", 1)[-1].split()
        row = dict(zip(fields[::2], fields[1::2]))
        if "scene-serial" not in row:
            continue
        scene = int(row["scene-serial"])
        if "gpu-frame" in row:
            gpu[scene, int(row["gpu-frame"])] = int(row["gpu-us"]) / 1000
        if "gpu-mark-frame" in row and " gpu-present " in line:
            draw[scene, int(row["gpu-mark-frame"])] = float(line.split(" gpu-present ")[1].split()[0])
        if "pointer-events" in row:
            batches[scene, int(row["recorded-frame"])] = row

    samples = defaultdict(list)
    status = Counter()
    count = 0
    for key, row in batches.items():
        count += int(row["pointer-events"])
        first, last, sample, handoff = (int(row[name + "-ns"]) for name in
                                        ("pointer-first", "pointer-last", "pointer-sample", "handoff"))
        if not first <= last <= sample <= handoff:
            status["invalidTiming"] += 1
            continue
        samples["firstToSample"].append((sample - first) / 1e6)
        samples["lastToSample"].append((sample - last) / 1e6)
        samples["sampleToHandoff"].append((handoff - sample) / 1e6)
        if key in gpu:
            samples["gpuRender"].append(gpu[key])
        if key in draw:
            samples["gpuSwapchainPass"].append(draw[key])
        e = feedback.get(key)
        if not e or e["status"] != "presented":
            status[e["status"] if e else "missing"] += 1
            continue
        if stamps[stamp(e)] != 1:
            status["ambiguous"] += 1
            continue
        local = e.get("requestMonoNs", -1)
        if local < handoff or "requestNs" not in e or e["presentedNs"] < e["requestNs"]:
            status["invalidTiming"] += 1
            continue
        # Never subtract timestamps from different clocks. A Wayland surface
        # commit can differ from the intended swapchain image.
        status["matched"] += 1
        surface = e["presentedNs"] - e["requestNs"]
        samples["requestToSurface"].append(surface / 1e6)
        samples["firstToSurfaceEstimate"].append((local - first + surface) / 1e6)
        samples["lastToSurfaceEstimate"].append((local - last + surface) / 1e6)

    result = dict(origin=origin, batches=len(batches), events=count, noTurnEvents=no_turn, surface=status)
    if batches:
        start = min(int(row["pointer-first-ns"]) for row in batches.values())
        end = max(int(row["pointer-last-ns"]) for row in batches.values())
        result["changedSpanMs"] = (end - start) / 1e6
    result["ms"] = {name: dict(n=len(values), median=statistics.median(values),
                               p95=sorted(values)[math.ceil(.95 * len(values)) - 1], maximum=max(values))
                    for name, values in samples.items()}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--frames", type=Path, help="RAY_LOG_FRAMES log from the same process")
    args = parser.parse_args()
    with args.log.open(errors="replace") as stream:
        rows = [json.loads(line.split(" ", 1)[1]) for line in stream if line.startswith("presentation {")]
    if not rows:
        parser.error("No presentation records in the log.")
    report = summarize(rows)
    if args.frames:
        with args.frames.open(errors="replace") as stream:
            report["motion"] = motion(rows, stream)
    print(json.dumps(report, indent=2))
