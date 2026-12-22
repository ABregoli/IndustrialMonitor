#include <gtest/gtest.h>

#include "export/PdfWriter.h"

using namespace im;

TEST(Pdf, CrossReferenceTablePointsToObjects) {
    PdfWriter w;
    w.newPage();
    w.text(40, 40, "Qualità (100%) \\ €", 12);
    w.newPage();
    w.fillRect(10, 10, 50, 20, {1, 0, 0});
    const std::string pdf = w.build("Prova");
    EXPECT_EQ(pdf.substr(0, 8), "%PDF-1.4");
    EXPECT_NE(pdf.find("/Count 2"), std::string::npos);
    EXPECT_NE(pdf.find("Qualit\xE0 \\(100%\\) \\\\ \x80"), std::string::npos);
    const auto xref = std::stoul(pdf.substr(pdf.find("startxref\n") + 10));
    ASSERT_EQ(pdf.substr(xref, 4), "xref");
    std::size_t entry = pdf.find("0000000000 65535 f \n", xref) + 20;
    for (int i = 1; pdf.compare(entry, 7, "trailer") != 0; ++i, entry += 20) {
        const auto offset = std::stoul(pdf.substr(entry, 10));
        const std::string head = std::to_string(i) + " 0 obj";
        EXPECT_EQ(pdf.substr(offset, head.size()), head);
    }
}

TEST(Pdf, FitTruncatesWithoutBreakingUtf8) {
    const std::string s = "Velocità ridotta àèìòù àèìòù àèìòù";
    for (double w = 20; w < 200; w += 3) {
        const auto f = PdfWriter::fit(s, w, 10);
        EXPECT_LE(PdfWriter::textWidth(f, 10), std::max(w, PdfWriter::textWidth("...", 10)));
        int pending = 0;
        for (char ch : f) {
            const auto c = static_cast<unsigned char>(ch);
            if (pending) { EXPECT_EQ(c & 0xC0, 0x80); --pending; } else if (c >= 0xC0) pending = 1;
        }
        EXPECT_EQ(pending, 0);
    }
}
