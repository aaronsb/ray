// The climate as rows of a module of tools/graph, printed with --with climate.
#pragma once
#include "../graph/graph.h"
// Adds them to these kinds. They know a body only by the names of its properties,
// which are those of tools/system.
void addClimate(graph::Module& to, graph::Kinds kinds);
