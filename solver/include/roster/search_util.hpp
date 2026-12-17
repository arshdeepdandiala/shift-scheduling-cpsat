// Small pieces shared by the searches: a seeded random generator, a clock, the random kick, and the rule for which
// of two rosters is better.
#pragma once

#include <chrono>
#include <cstdint>
#include <random>

#include "roster/scorer.hpp"

namespace roster {

class Rng {
public:
    explicit Rng(std::uint64_t seed) : gen_(seed) {}
    int below(int n) { return std::uniform_int_distribution<int>(0, n - 1)(gen_); }
    int between(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(gen_); }
    double unit() { return std::uniform_real_distribution<double>(0.0, 1.0)(gen_); }
    std::mt19937_64& engine() { return gen_; }

private:
    std::mt19937_64 gen_;
};

class Clock {
public:
    Clock() : start_(std::chrono::steady_clock::now()) {}
    [[nodiscard]] double seconds() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    }

private:
    std::chrono::steady_clock::time_point start_;
};

// A legal roster beats any roster that breaks a rule; among legal rosters, lower cost wins; among broken ones,
// lower weighted score wins.
inline bool better(bool legal_a, std::int64_t cost_a, std::int64_t weighted_a, bool legal_b, std::int64_t cost_b,
                   std::int64_t weighted_b) {
    if (legal_a != legal_b) return legal_a;
    return legal_a ? cost_a < cost_b : weighted_a < weighted_b;
}

// Random block swaps (length 2 to 7) between random pairs of employees, made whatever they cost.
void kick(Evaluator& ev, Rng& rng, int swaps);

}  // namespace roster
