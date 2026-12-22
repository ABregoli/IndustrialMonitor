#pragma once
#include <string>
#include <vector>

#include "analytics/Analytics.h"
#include "core/Csv.h"

namespace im {

enum class ReportType { ShiftOee, DailyOee, Alarms, Stops, Comparison };
inline constexpr int kReportTypeCount = 5;

struct ReportColumn { std::string title; double weight = 1; bool numeric = false; };
struct ReportCell {
    std::string text;
    double value = 0;       // usato nel CSV quando la colonna e' numerica
    int decimals = 0;
    bool number = false;
    ReportCell(std::string t = {}) : text(std::move(t)) {}
    ReportCell(double v, int dec, std::string display) : text(std::move(display)), value(v), decimals(dec), number(true) {}
};
struct ReportTable { std::string title; std::vector<ReportColumn> columns; std::vector<std::vector<ReportCell>> rows; };
struct ReportBar { std::string label; double value = 0; std::string display; double target = -1; };
struct ReportBarChart { std::string title; std::vector<ReportBar> bars; double maximum = 0; };

struct ReportDocument {
    std::string title, plant, period, selection;
    std::vector<std::pair<std::string, std::string>> kpis;
    std::vector<ReportBarChart> charts;
    std::vector<ReportTable> tables;
};

namespace report {

std::string title(ReportType type);
std::string fileStem(ReportType type);
ReportDocument build(ReportType type, Repository& repo, const AppConfig& config, const AnalyticsResult& data);
void savePdf(const ReportDocument& doc, const std::string& utf8Path);
void saveCsv(const ReportDocument& doc, const CsvOptions& options, const std::string& utf8Path);

}  // namespace report
}  // namespace im
