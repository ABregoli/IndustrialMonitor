#include "communication/ModbusTcpClient.h"

#include <winsock2.h>

#include <stdexcept>

#include "communication/TcpConnect.h"

namespace im {
ModbusTcpClient::ModbusTcpClient(std::string host, std::uint16_t port, int timeoutMs)
    : host_(std::move(host)), port_(port), timeoutMs_(timeoutMs) {}

ModbusTcpClient::~ModbusTcpClient() { close(); }

void ModbusTcpClient::close() {
    if (socket_ != kInvalid) closeTcp(socket_);
    socket_ = kInvalid;
}

void ModbusTcpClient::connect() {
    close();
    try {
        socket_ = connectTcp(host_, port_, timeoutMs_);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Modbus: ") + e.what());
    }
}

void ModbusTcpClient::sendAll(const std::uint8_t* data, int size) {
    while (size > 0) {
        const int n = send(static_cast<SOCKET>(socket_), reinterpret_cast<const char*>(data), size, 0);
        if (n <= 0) { close(); throw std::runtime_error("Modbus: invio interrotto"); }
        data += n;
        size -= n;
    }
}

void ModbusTcpClient::receiveAll(std::uint8_t* data, int size) {
    while (size > 0) {
        const int n = recv(static_cast<SOCKET>(socket_), reinterpret_cast<char*>(data), size, 0);
        if (n <= 0) { close(); throw std::runtime_error("Modbus: nessuna risposta"); }
        data += n;
        size -= n;
    }
}

std::vector<std::uint8_t> ModbusTcpClient::request(std::uint8_t function, std::uint8_t unit, std::uint16_t address, std::uint16_t count, std::size_t bytes) {
    if (!connected()) throw std::runtime_error("Modbus: non connesso");
    const std::uint16_t id = ++transaction_;
    const auto hi = [](std::uint16_t v) { return static_cast<std::uint8_t>(v >> 8); };
    const auto lo = [](std::uint16_t v) { return static_cast<std::uint8_t>(v & 0xFF); };
    const std::uint8_t request[12] = {hi(id), lo(id), 0, 0, 0, 6, unit, function, hi(address), lo(address), hi(count), lo(count)};
    sendAll(request, sizeof request);

    std::uint8_t header[8];
    receiveAll(header, sizeof header);
    const int length = header[4] << 8 | header[5];
    const bool coherent = header[0] == hi(id) && header[1] == lo(id) && header[2] == 0 && header[3] == 0 && header[6] == unit;
    if (!coherent || length < 3 || length > 253) { close(); throw std::runtime_error("Modbus: risposta incoerente"); }
    std::vector<std::uint8_t> body(static_cast<std::size_t>(length) - 2);
    receiveAll(body.data(), static_cast<int>(body.size()));
    // Un'eccezione Modbus e' una risposta valida: la connessione resta utilizzabile.
    if (header[7] == (function | 0x80)) throw ModbusError(body[0]);
    if (header[7] != function || body.size() != 1 + bytes || body[0] != bytes) {
        close();
        throw std::runtime_error("Modbus: risposta incoerente");
    }
    body.erase(body.begin());
    return body;
}

std::vector<std::uint16_t> ModbusTcpClient::readHoldingRegisters(std::uint8_t unit, std::uint16_t address, std::uint16_t count) {
    if (count == 0 || count > 125) throw std::invalid_argument("Modbus: numero di registri non valido");
    const auto data = request(0x03, unit, address, count, count * 2u);
    std::vector<std::uint16_t> out(count);
    for (std::size_t i = 0; i < count; ++i) out[i] = static_cast<std::uint16_t>(data[i * 2] << 8 | data[1 + i * 2]);
    return out;
}

std::vector<bool> ModbusTcpClient::readCoils(std::uint8_t unit, std::uint16_t address, std::uint16_t count) {
    if (count == 0 || count > 2000) throw std::invalid_argument("Modbus: numero di bit non valido");
    const auto data = request(0x01, unit, address, count, (count + 7u) / 8u);
    std::vector<bool> out(count);
    for (std::size_t i = 0; i < count; ++i) out[i] = data[i / 8] >> (i % 8) & 1;
    return out;
}

}  // namespace im
