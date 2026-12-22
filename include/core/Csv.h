#pragma once
#include <string>
#include <vector>

namespace im {

struct CsvOptions {
    char separator = ';';
    bool decimalComma = true;
    bool utf8Bom = true;  // necessario perche' Excel riconosca gli accenti
};

class CsvWriter {
public:
    explicit CsvWriter(CsvOptions options = {}) : options_(options) {}
    void row(const std::vector<std::string>& cells);
    std::string number(double value, int decimals = 2) const;
    const std::string& text() const { return text_; }
    // Scrive su file; lancia std::runtime_error se il file non e' scrivibile.
    void save(const std::string& utf8Path) const;

private:
    CsvOptions options_;
    std::string text_;
};

}  // namespace im
