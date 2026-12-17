// roster: command line for the C++ search.
//
//   roster info     <instance.txt>
//   roster evaluate <instance.txt> <roster.xml>
//   roster solve    <instance.txt> [--method greedy|hill] [--time 10] [--seed 1] [--out roster.xml]
//
// `solve` prints one summary line of key=value pairs (read by scripts/) and then the score breakdown.
#include <cstdlib>
#include <exception>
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

namespace {

int usage() {
    std::cerr << "usage:\n"
                 "  roster info <instance.txt>\n"
                 "  roster evaluate <instance.txt> <roster.xml>\n"
                 "  roster solve <instance.txt> [--method greedy|hill] [--time SECONDS] [--seed N] [--out FILE]\n";
    return 2;
}

void print_result_line(const roster::Instance& inst, std::string_view method, const roster::Breakdown& b,
                       double seconds, std::uint64_t seed, std::int64_t moves) {
    std::cout << "instance=" << inst.name << " method=" << method << " seed=" << seed << " objective=" << b.cost()
              << " legal=" << (b.legal() ? 1 : 0) << " seconds=" << std::fixed << std::setprecision(3) << seconds
              << " moves=" << moves << "\n";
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
        if (cmd == "evaluate" && args.size() == 3) {
            const auto inst = roster::read_instance(args[1]);
            const auto b = roster::evaluate(inst, roster::read_roster_xml(args[2], inst));
            std::cout << b.summary() << "\n";
            return b.legal() ? 0 : 1;
        }
        if (cmd == "solve" && args.size() >= 2) {
            const auto inst = roster::read_instance(args[1]);
            std::string method = "hill";
            std::string out;
            roster::SearchOptions opt;
            for (std::size_t k = 2; k < args.size(); ++k) {
                const auto& a = args[k];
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
                else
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
