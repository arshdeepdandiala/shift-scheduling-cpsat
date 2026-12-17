// Scoring one move with the running totals against scoring the whole roster again, on a synthetic instance the size
// of benchmark instance 12 (60 staff, 4 weeks, 10 shift types). This is the speed-up the search depends on.
#include <benchmark/benchmark.h>

#include <sstream>
#include <vector>

#include "roster/greedy.hpp"
#include "roster/instance.hpp"
#include "roster/scorer.hpp"
#include "roster/search_util.hpp"

namespace {

using namespace roster;

Instance synthetic(int weeks, int staff, int shifts) {
    Rng rng(2026);
    const int h = 7 * weeks;
    std::ostringstream s;
    s << "SECTION_HORIZON\n" << h << "\n\nSECTION_SHIFTS\n";
    for (int t = 0; t < shifts; ++t) s << "T" << t << "," << 60 * rng.between(4, 10) << ",\n";
    s << "\nSECTION_STAFF\n";
    for (int i = 0; i < staff; ++i) {
        s << "S" << i << ",";
        for (int t = 0; t < shifts; ++t) s << (t ? "|" : "") << "T" << t << "=" << h;
        s << "," << 480 * h * 5 / 7 << "," << 480 * h / 2 << ",5,2,2," << weeks / 2 << "\n";
    }
    s << "\nSECTION_DAYS_OFF\n\nSECTION_SHIFT_ON_REQUESTS\n";
    for (int k = 0; k < staff * 3; ++k)
        s << "S" << rng.below(staff) << "," << rng.below(h) << ",T" << rng.below(shifts) << ",2\n";
    s << "\nSECTION_SHIFT_OFF_REQUESTS\n";
    for (int k = 0; k < staff * 3; ++k)
        s << "S" << rng.below(staff) << "," << rng.below(h) << ",T" << rng.below(shifts) << ",2\n";
    s << "\nSECTION_COVER\n";
    for (int d = 0; d < h; ++d)
        for (int t = 0; t < shifts; ++t) s << d << ",T" << t << "," << rng.between(1, 5) << ",100,1\n";
    return parse_instance(s.str(), "synthetic");
}

std::vector<Move> moves(const Instance& inst, int count) {
    Rng rng(7);
    std::vector<Move> out;
    for (int k = 0; k < count; ++k) {
        const int i = rng.below(inst.num_staff());
        int j = rng.below(inst.num_staff() - 1);
        if (j >= i) ++j;
        const int d = rng.below(inst.horizon);
        out.push_back(k % 2 ? Move::swap(i, j, d) : Move::change(i, d, rng.between(-1, inst.num_shifts() - 1)));
    }
    return out;
}

void BM_MoveDelta(benchmark::State& state) {
    const auto inst = synthetic(4, 60, 10);
    Evaluator ev(inst, greedy(inst));
    const auto ms = moves(inst, 4096);
    std::size_t k = 0;
    for (auto _ : state) {
        benchmark::DoNotOptimize(ev.delta(ms[k++ & 4095]));
    }
}
BENCHMARK(BM_MoveDelta);

void BM_FullEvaluate(benchmark::State& state) {
    const auto inst = synthetic(4, 60, 10);
    const auto r = greedy(inst);
    for (auto _ : state) {
        benchmark::DoNotOptimize(evaluate(inst, r));
    }
}
BENCHMARK(BM_FullEvaluate);

}  // namespace
