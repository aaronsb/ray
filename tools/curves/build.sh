#!/bin/sh
set -eu
c++ -O3 -std=c++20 -Wall -Wextra bench.cpp -lOpenGL -lEGL -o bench
