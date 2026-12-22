#pragma once
#include "communication/OpcUaClient.h"
#include "communication/PlcDataProvider.h"

namespace im {

// Provider LIVE per server OPC UA.
class OpcUaDataProvider : public PlcDataProvider {
public:
    OpcUaDataProvider(std::vector<MachineConfig> machines, OpcUaClient::Options options);
};

}  // namespace im
