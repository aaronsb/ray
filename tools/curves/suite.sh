#!/bin/sh
set -eu
sh build.sh
MASK=1 python3 run.py small
python3 run.py full --width 1920
python3 run.py vid --movie 193
python3 run.py hd --width 1920 --movie 193
python3 run.py wood --movie 97 --scene forest
