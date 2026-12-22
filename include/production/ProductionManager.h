#pragma once
#include <functional>
#include <map>
#include <vector>

#include "core/Types.h"
#include "oee/ShiftCalendar.h"

namespace im {

// Trasforma i contatori cumulativi e gli stati campionati in record di
// produzione a intervallo fisso e nei totali del turno corrente.
// Usata dal solo thread di elaborazione.
class ProductionManager {
public:
    using RecordSink = std::function<void(const ProductionRecord&)>;

    ProductionManager(std::vector<MachineConfig> machines, const ShiftCalendar& calendar,
                      int intervalSec, int maxGapSec, RecordSink sink);

    void setIntervalSec(int seconds) { intervalMs_ = seconds * 1000LL; }

    // Ripristina i totali del turno in corso dopo un riavvio.
    void restoreShift(int machineId, const ShiftInstance& shift, const OeeSums& sums);

    void process(const MachineSample& sample, TimeMs ts);
    const OeeSums& shiftSums(int machineId) const;
    void flushAll();

private:
    struct Track {
        MachineConfig config;
        bool hasTime = false;
        TimeMs lastTs = 0;
        MachineStatus lastStatus = MachineStatus::Offline;
        bool hasCounters = false;
        std::uint64_t good = 0, scrap = 0;
        TimeMs countersTs = 0;
        ShiftInstance shift;
        OeeSums shiftSums;
        ProductionRecord open;
        bool hasOpen = false;
    };

    void addTime(Track& t, MachineStatus status, TimeMs from, TimeMs to);
    void addCounts(Track& t, const MachineSample& s, TimeMs ts);
    void enterSegment(Track& t, TimeMs ts);
    void flush(Track& t);
    TimeMs bucketEnd(TimeMs ts) const { return (ts / intervalMs_ + 1) * intervalMs_; }

    const ShiftCalendar& calendar_;
    TimeMs intervalMs_;
    TimeMs maxGapMs_;
    RecordSink sink_;
    std::map<int, Track> tracks_;
};

}  // namespace im
