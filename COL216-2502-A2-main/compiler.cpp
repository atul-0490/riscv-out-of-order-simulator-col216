#include <cctype>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

std::string trim(const std::string& s) { 
    int i = 0;
    int j = static_cast<int>(s.size()) - 1;
    while (i <= j && std::isspace(static_cast<unsigned char>(s[i]))) i++;
    while (j >= i && std::isspace(static_cast<unsigned char>(s[j]))) j--;
    if (i > j) return "";
    return s.substr(i, j - i + 1);
}

std::string stripComment(const std::string& s) {
    std::size_t p = s.find('#');
    if (p == std::string::npos) return s;
    return s.substr(0, p);
}

std::vector<std::string> splitArgs(const std::string& s) {
    std::string normalized = s;
    for (char& c : normalized) {
        if (c == ',') c = ' ';
    }

    std::vector<std::string> out;
    std::istringstream iss(normalized);
    std::string tok;
    while (iss >> tok) {
        out.push_back(tok);
    }
    return out;
}

bool isIntegerToken(const std::string& t) {
    if (t.empty()) return false;
    int i = 0;
    if (t[0] == '-' || t[0] == '+') i = 1;
    if (i >= static_cast<int>(t.size())) return false;
    for (; i < static_cast<int>(t.size()); i++) {
        if (!std::isdigit(static_cast<unsigned char>(t[i]))) return false;
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: ./compiler <filename.s>\n";
        return 1;
    }

    std::string filename = argv[1];
    std::ifstream in(filename);
    if (!in.is_open()) {
        std::cerr << "Failed to open input file\n";
        return 1;
    }

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(line);
    }

    std::unordered_map<std::string, int> memory_labels;
    std::unordered_map<std::string, int> code_labels;
    std::vector<std::string> memory_lines;
    std::vector<std::pair<int, std::string>> code_lines;

    int mem_cursor = 0;
    int pc = 0;

    for (const auto& raw : lines) {
        std::string cleaned = trim(stripComment(raw));
        if (cleaned.empty()) {
            continue;
        }

        std::size_t colon = cleaned.find(':');
        if (colon != std::string::npos) {
            std::string label = trim(cleaned.substr(0, colon));
            std::string rest = trim(cleaned.substr(colon + 1));

            if (!label.empty() && label[0] == '.') {
                std::string bare = label.substr(1);
                memory_labels[label] = mem_cursor;
                if (!bare.empty()) {
                    memory_labels[bare] = mem_cursor;
                }

                if (!rest.empty()) {
                    std::istringstream iss(rest);
                    std::string tok;
                    while (iss >> tok) {
                        mem_cursor++;
                    }
                    memory_lines.push_back(label + ": " + rest);
                } else {
                    memory_lines.push_back(label + ":");
                }
                continue;
            }

            code_labels[label] = pc;
            if (!rest.empty()) {
                code_lines.push_back({pc, rest});
                pc++;
            }
            continue;
        }

        code_lines.push_back({pc, cleaned});
        pc++;
    }

    std::vector<std::string> out_code;
    out_code.reserve(code_lines.size());

    for (const auto& item : code_lines) {
        int cpc = item.first;
        std::string text = item.second;

        std::size_t sp = text.find(' ');
        std::string op = text;
        std::string args;
        if (sp != std::string::npos) {
            op = text.substr(0, sp);
            args = trim(text.substr(sp + 1));
        }

        if (op == "beq" || op == "bne" || op == "blt" || op == "ble") {
            std::vector<std::string> a = splitArgs(args);
            if (a.size() == 3) {
                auto it = code_labels.find(a[2]);
                if (it != code_labels.end()) {
                    a[2] = std::to_string(it->second - cpc);
                }
                out_code.push_back(op + " " + a[0] + ", " + a[1] + ", " + a[2]);
            } else {
                out_code.push_back(text);
            }
            continue;
        }

        if (op == "j") {
            std::string target = trim(args);
            std::vector<std::string> a = {"", "", target};
            auto it = code_labels.find(target);
            if (it == code_labels.end()) {
                throw std::runtime_error("Unknown label: " + a[2]);
            }
            target = std::to_string(it->second - cpc);
            out_code.push_back(op + " " + target);
            continue;
        }

        if (op == "lw" || op == "sw") {
            std::vector<std::string> a = splitArgs(args);
            if (a.size() == 2) {
                std::string memop = trim(a[1]);
                std::size_t l = memop.find('(');
                std::size_t r = memop.find(')');
                if (l != std::string::npos && r != std::string::npos && r > l) {
                    std::string off = trim(memop.substr(0, l));
                    std::string base = trim(memop.substr(l + 1, r - l - 1));
                    auto mit = memory_labels.find(off);
                    if (mit != memory_labels.end()) {
                        off = std::to_string(mit->second);
                    }
                    a[1] = off + "(" + base + ")";
                }
                out_code.push_back(op + " " + a[0] + ", " + a[1]);
            } else {
                out_code.push_back(text);
            }
            continue;
        }

        if (args.empty()) {
            out_code.push_back(op);
            continue;
        }

        std::vector<std::string> a = splitArgs(args);
        for (auto& tok : a) {
            if (!isIntegerToken(tok)) {
                auto mit = memory_labels.find(tok);
                if (mit != memory_labels.end()) {
                    tok = std::to_string(mit->second);
                }
            }
        }

        std::ostringstream oss;
        oss << op << " ";
        for (int i = 0; i < static_cast<int>(a.size()); i++) {
            if (i) oss << ", ";
            oss << a[i];
        }
        out_code.push_back(oss.str());
    }

    std::ofstream out(filename, std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "Failed to open output file\n";
        return 1;
    }

    for (const auto& ml : memory_lines) {
        out << ml << "\n";
    }
    for (const auto& cl : out_code) {
        out << cl << "\n";
    }

    return 0;
}
