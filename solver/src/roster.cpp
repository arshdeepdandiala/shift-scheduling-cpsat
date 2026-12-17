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

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Position of the next start tag <name ...> or <name> at or after pos, before end; npos if none. A tag whose name
// only starts with `name` (such as <Employees> for <Employee>) does not count.
std::size_t find_tag(const std::string& text, const std::string& name, std::size_t pos, std::size_t end) {
    while ((pos = text.find("<" + name, pos)) != std::string::npos && pos < end) {
        const std::size_t after = pos + 1 + name.size();
        if (after < text.size() && (is_space(text[after]) || text[after] == '>' || text[after] == '/')) return pos;
        pos = after;
    }
    return std::string::npos;
}

// End of the element whose start tag is at pos: the position just past </name>, or past "/>" for an empty element.
std::size_t element_end(const std::string& text, const std::string& name, std::size_t pos) {
    const auto gt = text.find('>', pos);
    if (gt == std::string::npos) throw std::runtime_error("unclosed <" + name + ">");
    if (text[gt - 1] == '/') return gt + 1;
    const auto close = text.find("</" + name, gt);
    if (close == std::string::npos) throw std::runtime_error("missing </" + name + ">");
    const auto close_gt = text.find('>', close);
    if (close_gt == std::string::npos) throw std::runtime_error("unclosed </" + name + ">");
    return close_gt + 1;
}

// Value of attribute `name` in the start tag at pos, in single or double quotes, spaces allowed around '='.
std::string attribute(const std::string& text, std::size_t pos, const std::string& name) {
    const auto gt = text.find('>', pos);
    const std::string tag = text.substr(pos, gt - pos);
    std::size_t k = 0;
    while ((k = tag.find(name, k)) != std::string::npos) {
        const bool starts_word = k > 0 && is_space(tag[k - 1]);
        std::size_t e = k + name.size();
        while (e < tag.size() && is_space(tag[e])) ++e;
        if (starts_word && e < tag.size() && tag[e] == '=') {
            ++e;
            while (e < tag.size() && is_space(tag[e])) ++e;
            if (e < tag.size() && (tag[e] == '"' || tag[e] == '\'')) {
                const auto close = tag.find(tag[e], e + 1);
                if (close != std::string::npos) return tag.substr(e + 1, close - e - 1);
            }
        }
        k += name.size();
    }
    throw std::runtime_error("<Employee> without ID");
}

// Trimmed text of the first <name> element inside [pos, end). Throws if missing.
std::string child_text(const std::string& text, const std::string& name, std::size_t pos, std::size_t end) {
    const auto a = find_tag(text, name, pos, end);
    if (a == std::string::npos) throw std::runtime_error("missing <" + name + ">");
    const auto gt = text.find('>', a);
    const auto close = text.find("</" + name, gt);
    if (close == std::string::npos || close > end) throw std::runtime_error("missing </" + name + ">");
    return trim(text.substr(gt + 1, close - gt - 1));
}

// The text with XML comments blanked out, so a commented-out element is not read.
std::string without_comments(std::string text) {
    std::size_t a = 0;
    while ((a = text.find("<!--", a)) != std::string::npos) {
        const auto b = text.find("-->", a);
        const auto stop = b == std::string::npos ? text.size() : b + 3;
        for (std::size_t k = a; k < stop; ++k)
            if (!is_space(text[k])) text[k] = ' ';
        a = stop;
    }
    return text;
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

Roster parse_roster_xml(const std::string& raw, const Instance& inst) {
    const std::string text = without_comments(raw);
    Roster r(inst);
    std::size_t pos = 0;
    while ((pos = find_tag(text, "Employee", pos, text.size())) != std::string::npos) {
        const auto end = element_end(text, "Employee", pos);
        const std::string id = attribute(text, pos, "ID");
        const int i = inst.staff_index(id);
        if (i < 0) throw std::runtime_error("roster names unknown staff " + id);

        std::size_t a = pos + 1;
        while ((a = find_tag(text, "Assign", a, end)) != std::string::npos) {
            const auto a_end = element_end(text, "Assign", a);
            const int d = std::stoi(child_text(text, "Day", a, a_end));
            const std::string shift = child_text(text, "Shift", a, a_end);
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
