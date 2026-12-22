#pragma once
#include <string>

#include "charts/BaseChart.h"

namespace im::charts::chart_export {

// Lanciano std::runtime_error se il file non e' scrivibile.
void png(BaseChart& chart, const std::string& utf8Path);
void csv(const BaseChart& chart, const CsvOptions& options, const std::string& utf8Path);
void widgetPng(Fl_Widget& widget, const std::string& utf8Path);

}  // namespace im::charts::chart_export
