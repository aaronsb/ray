"""Read a single Ray process's RAY_LOG_PRESENTATION log."""
import argparse
from collections import Counter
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
        series = surface, e["scene"]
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


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    with args.log.open(errors="replace") as stream:
        rows = [json.loads(line.split(" ", 1)[1]) for line in stream if line.startswith("presentation {")]
    if not rows:
        parser.error("No presentation records in the log.")
    print(json.dumps(summarize(rows), indent=2))
