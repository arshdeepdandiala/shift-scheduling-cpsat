#include "roster/roster.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace roster {
namespace {

std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

// Text between <tag> and </tag>, searching from pos inside [pos, end). Throws if missing.
std::string element(const std::string& text, const std::string& tag, std::size_t pos, std::size_t end) {
    const std::string open = "<" + tag + ">";
    const std::string close = "</" + tag + ">";
    const auto a = text.find(open, pos);
    const auto b = text.find(close, a == std::string::npos ? pos : a);
    if (a == std::string::npos || b == std::string::npos || b > end) throw std::runtime_error("missing <" + tag + ">");
    return trim(text.substr(a + open.size(), b - a - open.size()));
}

}  // namespace

std::string Roster::grid(const Instance& inst) const {
    std::string out;
    for (int i = 0; i < staff_; ++i) {
        out += inst.staff[static_cast<std::size_t>(i)].id + ":";
        for (int d = 0; d < horizon_; ++d) {
            const int t = get(i, d);
            out += " " + (t == kOff ? std::string("-") : inst.shifts[static_cast<std::size_t>(t)].id);
        }
        out += "\n";
    }
    return out;
}

Roster parse_roster_xml(const std::string& text, const Instance& inst) {
    Roster r(inst);
    std::size_t pos = 0;
    while ((pos = text.find("<Employee", pos)) != std::string::npos) {
        const auto tag_end = text.find('>', pos);
        const auto end = text.find("</Employee>", pos);
        if (tag_end == std::string::npos || end == std::string::npos) throw std::runtime_error("unclosed <Employee>");
        const std::string tag = text.substr(pos, tag_end - pos);
        const auto q = tag.find("ID=\"");
        if (q == std::string::npos) throw std::runtime_error("<Employee> without ID");
        const std::string id = tag.substr(q + 4, tag.find('"', q + 4) - q - 4);
        const int i = inst.staff_index(id);
        if (i < 0) throw std::runtime_error("roster names unknown staff " + id);

        std::size_t a = tag_end;
        while ((a = text.find("<Assign>", a)) != std::string::npos && a < end) {
            const auto a_end = text.find("</Assign>", a);
            const int d = std::stoi(element(text, "Day", a, a_end));
            const std::string shift = element(text, "Shift", a, a_end);
            const int t = inst.shift_index(shift);
            if (d < 0 || d >= inst.horizon) throw std::runtime_error("day outside the horizon for staff " + id);
            if (t < 0) throw std::runtime_error("unknown shift " + shift + " for staff " + id);
            if (r.works(i, d)) throw std::runtime_error(id + " has two shifts on day " + std::to_string(d));
            r.set(i, d, t);
            a = a_end;
        }
        pos = end;
    }
    return r;
}

Roster read_roster_xml(const std::filesystem::path& path, const Instance& inst) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::stringstream buf;
    buf << in.rdbuf();
    return parse_roster_xml(buf.str(), inst);
}

void write_roster_xml(const Roster& roster, const Instance& inst, const std::filesystem::path& path) {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot write " + path.string());
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Roster>\n";
    out << "  <SchedulingPeriodFile>" << inst.name << ".ros</SchedulingPeriodFile>\n";
    for (int i = 0; i < roster.staff(); ++i) {
        out << "  <Employee ID=\"" << inst.staff[static_cast<std::size_t>(i)].id << "\">\n";
        for (int d = 0; d < roster.horizon(); ++d) {
            const int t = roster.get(i, d);
            if (t == kOff) continue;
            out << "    <Assign><Day>" << d << "</Day><Shift>" << inst.shifts[static_cast<std::size_t>(t)].id
                << "</Shift></Assign>\n";
        }
        out << "  </Employee>\n";
    }
    out << "</Roster>\n";
}

}  // namespace roster
