#pragma once
#include "communication/MemoryClient.h"
#include "communication/ModbusTcpClient.h"

namespace im {

// PLC Schneider (M221, M241, M251, M340, M580...) letti via Modbus TCP con gli
// indirizzi del programma del PLC. %MWn e' il registro n, %Mn il bit n.
//
// Indirizzo: modbus://host[:porta][/unita']. Variabili: "%MW100", "%MW100:DINT"
// (parole 100 e 101, prima la meno significativa), "%MW100:REAL", "%MW100.3", "%M10".
// %MD e %MF non sono accettati: indicano parole diverse da un modello all'altro.
class SchneiderClient : public MemoryClient {
public:
    SchneiderClient(const std::string& url, int timeoutMs);
    static bool validEndpoint(const std::string& url);
    static bool validNode(const std::string& node) { return address(node).has_value(); }

protected:
    void openLink() override { modbus_.connect(); }
    void closeLink() override { modbus_.close(); }
    std::string where() const override { return url_; }
    std::optional<Address> parse(const std::string& node) const override { return address(node); }
    Layout layout(int area) const override;
    std::string fetch(int area, int block, int start, int units) override;
    std::vector<Node> children(const std::string& parent) override;

private:
    struct Target { std::string host; std::uint16_t port; std::uint8_t unit; };
    static std::optional<Target> target(const std::string& url);
    static std::optional<Address> address(const std::string& node);

    std::string url_;
    std::uint8_t unit_ = 255;
    ModbusTcpClient modbus_;
};

}  // namespace im
