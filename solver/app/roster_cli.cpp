// roster: command line for the C++ search.
//
//   roster info     <instance.txt>
//   roster evaluate <instance.txt> <roster.xml> [--fairness MU]
//   roster solve    <instance.txt> [--method greedy|hill|tabu] [--time 10] [--seed 1] [--out roster.xml]
//                   [--history history.csv] [--no-blocks] [--no-pairs] [--no-replans] [--fixed-penalties]
//                   [--fairness-guide] [--no-fairness-moves] [--chains]
//                   [--no-restarts] [--fairness MU]
//                   [--set name=value ...]   tabu parameters: candidates, focus_days, share_change, share_pair,
//                                            share_swap, share_repair, tenure_min, tenure_max, tenure_add,
//                                            penalty_period, penalty_step, stall_limit, replan_staff,
//                                            replan_share, kick_size, chain_depth, chain_period,
//                                            tabu_attribute (value or cell)
//
// The --no-... switches turn off one part of the tabu search each, for the ablation study; --fairness-guide turns on
// the fairness guide, which is off by default (docs/plan.md section 2.4). --fairness sets the weight
// of the fairness spread on a business-case instance (points per 0.01 unpopular shifts; docs/plan.md section 2.4).
//
// `solve` prints one summary line of key=value pairs (read by scripts/) and then the score breakdown.
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "roster/greedy.hpp"
#include "roster/hill_climb.hpp"
#include "roster/instance.hpp"
#include "roster/roster.hpp"
#include "roster/scorer.hpp"
#include "roster/search_util.hpp"
#include "roster/tabu.hpp"

namespace {

int usage() {
    std::cerr << "usage:\n"
                 "  roster info <instance.txt>\n"
                 "  roster evaluate <instance.txt> <roster.xml> [--fairness MU]\n"
                 "  roster solve <instance.txt> [--method greedy|hill|tabu] [--time SECONDS] [--seed N] [--out FILE]\n"
                 "               [--history FILE] [--no-blocks] [--no-pairs] [--no-replans] [--fixed-penalties] "
                 "[--fairness-guide] [--no-fairness-moves] [--chains] "
                 "[--no-restarts] [--fairness MU] [--set NAME=VALUE]\n";
    return 2;
}

void print_result_line(const roster::Instance& inst, std::string_view method, const roster::Breakdown& b,
                       double seconds, std::uint64_t seed, std::int64_t moves) {
    std::cout << "instance=" << inst.name << " method=" << method << " seed=" << seed << " objective=" << b.cost()
              << " legal=" << (b.legal() ? 1 : 0) << " spread=" << b.spread << " seconds=" << std::fixed
              << std::setprecision(3) << seconds << " moves=" << moves << "\n";
}

// Sets one tabu parameter from "name=value". Returns false for an unknown name.
bool set_param(roster::TabuOptions& t, const std::string& kv) {
    const auto eq = kv.find('=');
    if (eq == std::string::npos) return false;
    const std::string name = kv.substr(0, eq);
    const std::string v = kv.substr(eq + 1);
    if (name == "candidates")
        t.candidates = std::stoi(v);
    else if (name == "focus_days")
        t.focus_days = std::stoi(v);
    else if (name == "share_change")
        t.share_change = std::stod(v);
    else if (name == "share_pair")
        t.share_pair = std::stod(v);
    else if (name == "share_swap")
        t.share_swap = std::stod(v);
    else if (name == "share_repair")
        t.share_repair = std::stod(v);
    else if (name == "tenure_min")
        t.tenure_min = std::stod(v);
    else if (name == "tenure_max")
        t.tenure_max = std::stod(v);
    else if (name == "tenure_add")
        t.tenure_add = std::stoi(v);
    else if (name == "penalty_period")
        t.penalty_period = std::stoi(v);
    else if (name == "penalty_step")
        t.penalty_step = std::stod(v);
    else if (name == "stall_limit")
        t.stall_limit = std::stoll(v);
    else if (name == "replan_staff")
        t.replan_staff = std::stoi(v);
    else if (name == "chain_depth")
        t.chain_depth = std::stoi(v);
    else if (name == "chain_period")
        t.chain_period = std::stoi(v);
    else if (name == "replan_share")
        t.replan_share = std::stod(v);
    else if (name == "tabu_attribute" && (v == "value" || v == "cell"))
        t.tabu_attribute =
            v == "value" ? roster::TabuOptions::Attribute::kValue : roster::TabuOptions::Attribute::kCell;
    else if (name == "kick_size")
        t.base.kick_size = std::stoi(v);
    else
        return false;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty()) return usage();
    try {
        const std::string& cmd = args[0];
        if (cmd == "info" && args.size() == 2) {
            const auto inst = roster::read_instance(args[1]);
            int weekends = inst.num_weekends();
            std::cout << inst.name << ": " << inst.num_staff() << " staff, " << inst.horizon << " days, "
                      << inst.num_shifts() << " shift types, " << weekends << " weekends\n";
            return 0;
        }
        if (cmd == "evaluate" && (args.size() == 3 || (args.size() == 5 && args[3] == "--fairness"))) {
            auto inst = roster::read_instance(args[1]);
            if (args.size() == 5) inst.fairness_weight = std::stoll(args[4]);
            const auto b = roster::evaluate(inst, roster::read_roster_xml(args[2], inst));
            std::cout << b.summary() << "\n";
            return b.legal() ? 0 : 1;
        }
        if (cmd == "solve" && args.size() >= 2) {
            auto inst = roster::read_instance(args[1]);
            std::string method = "hill";
            std::string out;
            std::string history;
            roster::TabuOptions tabu;
            roster::SearchOptions& opt = tabu.base;
            for (std::size_t k = 2; k < args.size(); ++k) {
                const auto& a = args[k];
                if (a == "--no-blocks") {
                    tabu.block_moves = false;
                    continue;
                }
                if (a == "--fairness-guide") {
                    tabu.fairness_guide = true;
                    continue;
                }
                if (a == "--no-fairness-moves") {
                    tabu.fairness_moves = false;
                    continue;
                }
                if (a == "--no-pairs") {
                    tabu.pair_moves = false;
                    continue;
                }
                if (a == "--chains") {
                    tabu.chains = true;
                    continue;
                }
                if (a == "--no-replans") {
                    tabu.replans = false;
                    continue;
                }
                if (a == "--fixed-penalties") {
                    tabu.adaptive_penalties = false;
                    continue;
                }
                if (a == "--no-restarts") {
                    tabu.restarts = false;
                    continue;
                }
                if (k + 1 >= args.size()) return usage();
                const auto& v = args[++k];
                if (a == "--method")
                    method = v;
                else if (a == "--time")
                    opt.time_limit = std::stod(v);
                else if (a == "--seed")
                    opt.seed = std::stoull(v);
                else if (a == "--out")
                    out = v;
                else if (a == "--history")
                    history = v;
                else if (a == "--fairness")
                    inst.fairness_weight = std::stoll(v);
                else if (a == "--set") {
                    if (!set_param(tabu, v)) return usage();
                } else
                    return usage();
            }
            const roster::Clock clock;
            roster::Roster result;
            std::int64_t moves = 0;
            if (method == "greedy") {
                result = roster::greedy(inst);
            } else if (method == "hill") {
                const auto res = roster::hill_climb(inst, roster::greedy(inst), opt);
                result = res.roster;
                moves = res.moves;
            } else if (method == "tabu") {
                const auto res = roster::tabu_search(inst, roster::greedy(inst), tabu);
                result = res.roster;
                moves = res.moves;
                std::cerr << "tabu: iterations=" << res.iterations << " replans=" << res.replans
                          << " chains=" << res.chains << "\n";
                if (!history.empty()) {
                    std::ofstream h(history);
                    h << "seconds,iteration,cost\n";
                    for (const auto& p : res.history) h << p.seconds << "," << p.iteration << "," << p.cost << "\n";
                }
            } else {
                return usage();
            }
            const auto b = roster::evaluate(inst, result);
            print_result_line(inst, method, b, clock.seconds(), opt.seed, moves);
            std::cout << b.summary() << "\n";
            if (!out.empty()) roster::write_roster_xml(result, inst, out);
            return 0;
        }
        return usage();
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 3;
    }
}
