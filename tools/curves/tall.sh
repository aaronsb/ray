#!/bin/sh
# Run after exporting 'tall' to a separate prairie.bin and regenerating groups.
set -eu
for plot in prairie groups; do
    MASK=1 python3 run.py small --scene "$plot"
    python3 run.py full --scene "$plot" --width 1920
done
python3 run.py vid --movie 193
python3 run.py hd --width 1920 --movie 193
