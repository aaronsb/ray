#!/bin/sh
# test.sh SYSTEM REGIONS TEST KEPT: bodies of the kept systems, before and after another star or orbit.
set -e
climates() { file=$1; shift; "$system" - --with climate "$@" < "$file"; }
system=$1 regions=$2 test=$3 kept=$4
climates "$kept/kept-190.jsonl" | "$regions" p12 > p12.json
climates "$kept/kept-190.jsonl" --set "star.mass=0.6 sun" | "$regions" p12 > p12-dim.json
climates "$kept/kept-1797.jsonl" | "$regions" p4 > p4.json
climates "$kept/kept-190.jsonl" | "$regions" p1 > p1.json # no air
climates "$kept/kept-190.jsonl" | "$regions" star > star.json
"$test" p12.json p12-dim.json p4.json p1.json star.json
