#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace im {

// Client Modbus TCP minimale (funzione 0x03, Read Holding Registers) con
// timeout su connessione, invio e ricezione. Lancia std::runtime_error.
class ModbusTcpClient {
public:
    ModbusTcpClient(std::string host, std::uint16_t port, int timeoutMs);
    ~ModbusTcpClient();
    ModbusTcpClient(const ModbusTcpClient&) = delete;
    ModbusTcpClient& operator=(const ModbusTcpClient&) = delete;

    void connect();
    void close();
    bool connected() const { return socket_ != kInvalid; }
    std::vector<std::uint16_t> readHoldingRegisters(std::uint8_t unit, std::uint16_t address, std::uint16_t count);

private:
    static constexpr std::uintptr_t kInvalid = ~std::uintptr_t{0};
    void sendAll(const std::uint8_t* data, int size);
    void receiveAll(std::uint8_t* data, int size);

    std::string host_;
    std::uint16_t port_;
    int timeoutMs_;
    std::uintptr_t socket_ = kInvalid;
    std::uint16_t transaction_ = 0;
};

}  // namespace im
