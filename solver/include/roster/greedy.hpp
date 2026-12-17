// Baseline 1: the supervisor's rule, filling the cover day by day.
//
// On each day, shifts are filled in order of how much a missing person costs (under-cover weight, then target). For
// each place the rule takes the employee who may legally work it, preferring someone part way through a run that is
// still too short, then someone without an off request for it, then someone who asked for it, then whoever has the
// smallest share of their maximum hours so far. Rules that look ahead (minimum hours, minimum runs) are only partly
// respected, as in a hand-made roster, so the result can break rules; the scorer counts them.
#pragma once

#include "roster/instance.hpp"
#include "roster/roster.hpp"

namespace roster {

Roster greedy(const Instance& inst);

}  // namespace roster
