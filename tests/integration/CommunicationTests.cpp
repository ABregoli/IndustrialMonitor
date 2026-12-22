#include <winsock2.h>
#include <ws2tcpip.h>

#include <gtest/gtest.h>

#include <atomic>

#include "../TestSupport.h"
#include "communication/AcquisitionService.h"
#include "communication/ModbusDataProvider.h"

using namespace im;

namespace {
// Server Modbus TCP minimale su localhost, un client alla volta.
class ModbusServer {
public:
    explicit ModbusServer(std::uint16_t port = 0) {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        if (bind(listener_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) throw std::runtime_error("bind");
        listen(listener_, 4);
        int len = sizeof a;
        getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &len);
        port_ = ntohs(a.sin_port);
        thread_ = std::thread([this] { serve(); });
    }
    ~ModbusServer() {
        stop_ = true;
        closesocket(listener_);
        if (client_ != INVALID_SOCKET) shutdown(client_, SD_BOTH);
        thread_.join();
        WSACleanup();
    }
    std::uint16_t port() const { return port_; }
    std::atomic<std::uint16_t> good{0};
    std::atomic<bool> exception{false};

private:
    void serve() {
        while (!stop_) {
            const SOCKET c = accept(listener_, nullptr, nullptr);
            if (c == INVALID_SOCKET) return;
            client_ = c;
            unsigned char q[12];
            while (recv(c, reinterpret_cast<char*>(q), 12, MSG_WAITALL) == 12) {
                const int n = q[10] << 8 | q[11];
                std::vector<unsigned char> r{q[0], q[1], 0, 0, 0, 0, q[6]};
                if (exception) {
                    r.insert(r.end(), {0x83, 2});
                } else {
                    const std::uint16_t g = good;
                    const std::uint16_t regs[14] = {3, 0, 0, static_cast<std::uint16_t>(g + 2), 0, g, 0, 2, 125, 480, 113, 0, 0, 0};
                    r.insert(r.end(), {3, static_cast<unsigned char>(n * 2)});
                    for (int i = 0; i < n; ++i) { r.push_back(static_cast<unsigned char>(regs[i] >> 8)); r.push_back(static_cast<unsigned char>(regs[i] & 0xFF)); }
                }
                r[5] = static_cast<unsigned char>(r.size() - 6);
                send(c, reinterpret_cast<const char*>(r.data()), static_cast<int>(r.size()), 0);
            }
            client_ = INVALID_SOCKET;
            closesocket(c);
        }
    }
    SOCKET listener_;
    std::atomic<SOCKET> client_{INVALID_SOCKET};
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

MachineConfig modbusMachine(int id, std::uint16_t port) {
    auto m = test::machine(id);
    m.modbus.port = port;
    return m;
}
}  // namespace

TEST(Modbus, ReadsAndDecodesMachine) {
    ModbusServer server;
    server.good = 500;
    ModbusDataProvider p({modbusMachine(1, server.port())}, 1000);
    p.connect();
    const auto s = p.read();
    ASSERT_EQ(s.samples.size(), 1u);
    const auto& m = s.samples[0];
    EXPECT_TRUE(m.online);
    EXPECT_EQ(m.status, MachineStatus::Warning);
    EXPECT_EQ(m.goodCount, 500u);
    EXPECT_EQ(m.totalCount, 502u);
    EXPECT_DOUBLE_EQ(m.speedPpm, 12.5);
    EXPECT_DOUBLE_EQ(m.lastCycleSec, 4.8);
    ASSERT_EQ(m.alarms.size(), 1u);
    EXPECT_EQ(m.alarms[0].code, 113);
}

TEST(Modbus, DeviceExceptionMarksMachineOfflineWithoutDroppingTheLink) {
    ModbusServer server;
    ModbusDataProvider p({modbusMachine(1, server.port())}, 1000);
    p.connect();
    server.exception = true;
    EXPECT_FALSE(p.read().samples[0].online);
    server.exception = false;
    EXPECT_TRUE(p.read().samples[0].online);
}

TEST(Modbus, OneUnreachableDeviceDoesNotStopTheOthers) {
    ModbusServer server;
    ModbusDataProvider p({modbusMachine(1, server.port()), modbusMachine(2, 1)}, 200);
    p.connect();
    const auto s = p.read();
    EXPECT_TRUE(s.samples[0].online);
    EXPECT_FALSE(s.samples[1].online);
}

TEST(Modbus, RejectsUnknownStatus) {
    std::vector<std::uint16_t> r(14, 0);
    r[0] = 77;
    EXPECT_THROW(ModbusDataProvider::decode(1, r), std::invalid_argument);
    EXPECT_THROW(ModbusDataProvider::decode(1, {1, 2}), std::invalid_argument);
}

TEST(Acquisition, ReconnectsAfterTheDeviceComesBack) {
    auto server = std::make_unique<ModbusServer>();
    const auto port = server->port();
    std::atomic<int> state{-1};
    AcquisitionService a(std::make_unique<ModbusDataProvider>(std::vector{modbusMachine(1, port)}, 200), {50, 50, 200},
                         [&](AcquisitionSnapshot s) { state = s.connected ? 1 : 0; });
    const auto waitFor = [&](int wanted) {
        for (int i = 0; i < 1000 && state != wanted; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return state == wanted;
    };
    EXPECT_TRUE(waitFor(1));
    server.reset();
    EXPECT_TRUE(waitFor(0));
    server = std::make_unique<ModbusServer>(port);
    EXPECT_TRUE(waitFor(1));
    a.stop();
}
