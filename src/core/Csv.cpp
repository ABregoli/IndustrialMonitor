#include "core/Csv.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "core/Path.h"

namespace im {

void CsvWriter::row(const std::vector<std::string>& cells) {
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i) text_ += options_.separator;
        std::string cell = cells[i];
        // Un testo che inizia con un operatore verrebbe eseguito come formula dal foglio di calcolo.
        if (!cell.empty() && std::string("=+@\t\r").find(cell[0]) != std::string::npos) cell.insert(0, "'");
        const bool quote = cell.find_first_of(std::string("\"\r\n") + options_.separator) != std::string::npos;
        if (!quote) { text_ += cell; continue; }
        text_ += '"';
        for (char c : cell) { if (c == '"') text_ += '"'; text_ += c; }
        text_ += '"';
    }
    text_ += "\r\n";
}

std::string CsvWriter::number(double value, int decimals) const {
    if (!std::isfinite(value)) return "";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, value);
    std::string s = buf;
    if (options_.decimalComma) std::replace(s.begin(), s.end(), '.', ',');
    return s;
}

void CsvWriter::save(const std::string& utf8Path) const {
    std::ofstream out(pathFromUtf8(utf8Path), std::ios::binary);
    if (!out) throw std::runtime_error("Impossibile scrivere il file " + utf8Path);
    if (options_.utf8Bom) out << "\xEF\xBB\xBF";
    out << text_;
    out.close();
    if (!out) throw std::runtime_error("Scrittura incompleta del file " + utf8Path);
}

}  // namespace im
