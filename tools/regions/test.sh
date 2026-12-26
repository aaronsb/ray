#!/bin/sh
# test.sh SYSTEM REGIONS TEST KEPT: bodies of the kept systems, before and after another star or orbit.
set -e
climates() { file=$1; shift; "$system" - --with climate "$@" < "$file"; }
system=$1 regions=$2 test=$3 kept=$4
climates "$kept/kept-190.jsonl" | "$regions" p12 > p12.json
climates "$kept/kept-190.jsonl" --set "star.mass=0.6 sun" | "$regions" p12 > p12-dim.json
climates "$kept/kept-1797.jsonl" | "$regions" p4 > p4.json
climates "$kept/kept-190.jsonl" --set p12.sea=0.64 | "$regions" p12 > p12-wet.json
climates "$kept/kept-1797.jsonl" | "$regions" p14 > dry.json # it has air, but no sea
climates "$kept/kept-190.jsonl" | "$regions" p1 > p1.json # no air
climates "$kept/kept-190.jsonl" | "$regions" star > star.json
# A file of heights that is not there, is none, or is cut short: a reason, and no answer.
head -c 5000 "$kept/../regions/ground-71.heights" > short.heights
for file in none.heights "$0" short.heights; do
  if climates "$kept/kept-190.jsonl" | "$regions" p12 --heights "$file" > bad.json 2> why.txt; then echo "FAILED: $file is taken for heights"; exit 1; fi
  [ -s why.txt ] && [ ! -s bad.json ] || { echo "FAILED: nobody says what is wrong with $file"; exit 1; }
done
"$test" p12.json p12-dim.json p12-wet.json p4.json dry.json p1.json star.json
