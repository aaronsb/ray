#!/bin/sh
# From tools/curves, after building the field exporter. Use a new output directory.
set -eu
out=${1:?give a new scratch directory}
FIELD=${FIELD:-../../field}
mkdir "$out"
cp plates.py "$out/"
for plot in final tall; do
    mkdir "$out/$plot"
    cp *.vert *.frag gpu.h bench.cpp *.sh *.py "$out/$plot/"
done
"$FIELD" prairie > "$out/final/prairie.bin"
"$FIELD" forest > "$out/final/forest.bin"
"$FIELD" tall > "$out/tall/prairie.bin"
(
    cd "$out/final"
    python3 inputs.py
    sh suite.sh
    python3 review.py
    python3 temporal.py > temporal.csv
    python3 film.py wood
)
(
    cd "$out/tall"
    python3 inputs.py
    sh build.sh
    sh tall.sh
    python3 handoff.py 960
    python3 handoff.py 1920
    python3 review.py
    python3 temporal.py > temporal.csv
    python3 film.py hd
)
(cd "$out" && python3 plates.py)
