#pragma once
#include "core/Types.h"

namespace im {

struct LossBreakdown {  // secondi di produzione persi
    double availabilityS = 0, speedS = 0, qualityS = 0;
    double total() const { return availabilityS + speedS + qualityS; }
};

namespace oee {

// OEE = Availability x Performance x Quality.
// Un indice con denominatore nullo e' "non definito" (nullopt), non zero:
//  - nessun tempo pianificato -> tutto non definito;
//  - tempo pianificato ma macchina mai operativa -> Availability 0, OEE 0;
//  - operativa senza pezzi -> Performance 0, OEE 0, Quality non definita.
OeeValue compute(const OeeSums& sums, bool capPerformance = true);

LossBreakdown losses(const OeeSums& sums);

}  // namespace oee
}  // namespace im
