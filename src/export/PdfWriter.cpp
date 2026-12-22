#include "export/PdfWriter.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <stdexcept>

#include "core/Path.h"

namespace im {
namespace {
// Larghezze AFM (millesimi di em) dei caratteri 32..126.
constexpr std::array<short, 95> kRegular{
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556,
    556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778,
    667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556,
    556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};
constexpr std::array<short, 95> kBold{
    278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556,
    556, 556, 333, 333, 584, 584, 584, 611, 975, 722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833, 722, 778,
    667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 333, 278, 333, 584, 556, 333, 556, 611, 556, 611, 556, 333, 611,
    611, 278, 278, 556, 278, 889, 611, 611, 611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500, 389, 280, 389, 584};

// UTF-8 -> WinAnsi per il solo blocco Latin-1 e l'euro; il resto diventa '?'.
std::string toWinAnsi(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        unsigned cp = c;
        std::size_t n = 1;
        if (c >= 0xF0) { cp = c & 0x07; n = 4; } else if (c >= 0xE0) { cp = c & 0x0F; n = 3; } else if (c >= 0xC0) { cp = c & 0x1F; n = 2; }
        for (std::size_t k = 1; k < n && i + k < s.size(); ++k) cp = cp << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        i += n;
        if (cp == 0x20AC) out += '\x80';
        else if (cp == 0x2013 || cp == 0x2014) out += '-';
        else if ((cp >= 32 && cp < 127) || (cp >= 0xA0 && cp <= 0xFF)) out += static_cast<char>(cp);
        else out += '?';
    }
    return out;
}

double glyph(unsigned char c, bool bold) {
    if (c >= 32 && c < 127) return (bold ? kBold : kRegular)[c - 32u];
    if (c >= 0xC0 && c <= 0xDC) return 700;  // maiuscole accentate
    if (c == 0xEC || c == 0xED || c == 0xEE || c == 0xEF) return 278;
    return 556;
}

std::string num(const char* fmt, auto... v) {
    char buf[200];
    std::snprintf(buf, sizeof buf, fmt, v...);
    return buf;
}
}  // namespace

PdfWriter::PdfWriter(bool landscape) : width_(landscape ? kA4Height : kA4Width), height_(landscape ? kA4Width : kA4Height) {}

void PdfWriter::newPage() {
    pages_.emplace_back();
    current_ = pageCount() - 1;
}

double PdfWriter::textWidth(const std::string& utf8, double size, bool bold) {
    double w = 0;
    for (char c : toWinAnsi(utf8)) w += glyph(static_cast<unsigned char>(c), bold);
    return w * size / 1000.0;
}

std::string PdfWriter::fit(const std::string& utf8, double maxWidth, double size, bool bold) {
    if (textWidth(utf8, size, bold) <= maxWidth) return utf8;
    std::string s = utf8;
    while (!s.empty() && textWidth(s + "...", size, bold) > maxWidth) {
        // Rimuove un intero carattere UTF-8: byte di continuazione e byte iniziale.
        while (s.size() > 1 && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
        s.pop_back();
    }
    return s + "...";
}

void PdfWriter::text(double x, double y, const std::string& utf8, double size, bool bold, PdfColor c) {
    std::string escaped;
    for (char ch : toWinAnsi(utf8)) {
        if (ch == '(' || ch == ')' || ch == '\\') escaped += '\\';
        escaped += ch;
    }
    pages_.at(static_cast<std::size_t>(current_)) +=
        num("BT %.3f %.3f %.3f rg /%s %.2f Tf %.2f %.2f Td (", c.r, c.g, c.b, bold ? "F2" : "F1", size, x, height_ - y) + escaped + ") Tj ET\n";
}

void PdfWriter::textRight(double right, double y, const std::string& utf8, double size, bool bold, PdfColor c) {
    text(right - textWidth(utf8, size, bold), y, utf8, size, bold, c);
}

void PdfWriter::line(double x1, double y1, double x2, double y2, double w, PdfColor c) {
    pages_.at(static_cast<std::size_t>(current_)) +=
        num("%.3f %.3f %.3f RG %.2f w %.2f %.2f m %.2f %.2f l S\n", c.r, c.g, c.b, w, x1, height_ - y1, x2, height_ - y2);
}

void PdfWriter::fillRect(double x, double y, double w, double h, PdfColor c) {
    pages_.at(static_cast<std::size_t>(current_)) +=
        num("%.3f %.3f %.3f rg %.2f %.2f %.2f %.2f re f\n", c.r, c.g, c.b, x, height_ - y - h, w, h);
}

std::string PdfWriter::build(const std::string& title) const {
    std::vector<std::string> objects;
    const int n = pageCount();
    std::string kids;
    for (int i = 0; i < n; ++i) kids += std::to_string(6 + i * 2) + " 0 R ";
    std::string safeTitle;
    for (char ch : toWinAnsi(title)) { if (ch == '(' || ch == ')' || ch == '\\') safeTitle += '\\'; safeTitle += ch; }
    objects.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    objects.push_back("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(n) + " >>");
    objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
    objects.push_back("<< /Title (" + safeTitle + ") /Producer (Industrial Monitor) >>");
    for (int i = 0; i < n; ++i) {
        objects.push_back(num("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %.2f %.2f] /Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> /Contents %d 0 R >>",
                              width_, height_, 7 + i * 2));
        const auto& content = pages_[static_cast<std::size_t>(i)];
        objects.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    }
    std::string pdf = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const std::size_t xref = pdf.size();
    pdf += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (std::size_t o : offsets) pdf += num("%010llu 00000 n \n", static_cast<unsigned long long>(o));
    pdf += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R /Info 5 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return pdf;
}

void PdfWriter::save(const std::string& utf8Path, const std::string& title) const {
    std::ofstream out(pathFromUtf8(utf8Path), std::ios::binary);
    if (!out) throw std::runtime_error("Impossibile scrivere il file " + utf8Path);
    const std::string data = build(title);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) throw std::runtime_error("Scrittura incompleta del file " + utf8Path);
}

}  // namespace im
