#pragma once
// Traduce i risultati dell'analisi nei modelli dei grafici. E' l'unico punto in
// cui dominio e ChartEngine si incontrano.
#include "analytics/Analytics.h"
#include "charts/BarChart.h"
#include "charts/HeatmapChart.h"
#include "charts/LineChart.h"
#include "charts/PieChart.h"
#include "charts/TimelineChart.h"

namespace im::dashboard {

double averageTarget(const AppConfig& c, const std::vector<int>& scope, double OeeParameters::*field);

void showOeeTrend(charts::LineChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showProductionTrend(charts::LineChart& chart, const AnalyticsResult& r);
void showSpeedTrend(charts::LineChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showCycleTrend(charts::LineChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showReliabilityTrend(charts::LineChart& chart, const AnalyticsResult& r, const AppConfig& c, bool mttr);

enum class GroupBy { Machine, Line, Shift };
void showOeeComparison(charts::BarChart& chart, const AnalyticsResult& r, const AppConfig& c, GroupBy by);
void showLineProduction(charts::BarChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showStops(charts::BarChart& chart, const AnalyticsResult& r, const AppConfig& c, GroupBy by);
void showLosses(charts::PieChart& chart, const AnalyticsResult& r);
void showStates(charts::PieChart& chart, const AnalyticsResult& r);

void showTopAlarms(charts::BarChart& chart, const AnalyticsResult& r);
void showTopMachines(charts::BarChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showSeverity(charts::PieChart& chart, const AnalyticsResult& r);
void showCategories(charts::BarChart& chart, const AnalyticsResult& r);
void showAlarmsByShift(charts::BarChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showAlarmsByHour(charts::BarChart& chart, const AnalyticsResult& r);
void showHeatmap(charts::HeatmapChart& chart, const AnalyticsResult& r, const AppConfig& c);
// Una riga per macchina; con una sola macchina, una riga per codice o causa.
void showAlarmTimeline(charts::TimelineChart& chart, const AnalyticsResult& r, const AppConfig& c);
void showStopTimeline(charts::TimelineChart& chart, const AnalyticsResult& r, const AppConfig& c);

}  // namespace im::dashboard
