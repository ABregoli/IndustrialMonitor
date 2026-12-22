#pragma once
#include "communication/PlcDataProvider.h"

namespace im {

// Provider LIVE per PLC EtherNet/IP.
class EtherNetIpDataProvider : public PlcDataProvider {
public:
    EtherNetIpDataProvider(std::vector<MachineConfig> machines, int timeoutMs);
};

}  // namespace im
