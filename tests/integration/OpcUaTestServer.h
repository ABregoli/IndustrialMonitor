#pragma once
// Server OPC UA di prova, usato dai test e da opcua_demo_server.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <gtest/gtest.h>
#include <open62541/plugin/accesscontrol_default.h>
#include <open62541/plugin/certificategroup_default.h>
#include <open62541/plugin/create_certificate.h>
#include <open62541/server.h>
#include <open62541/server_config_default.h>

#include <atomic>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace im::test {
inline constexpr const char* kNamespace = "urn:test:plant";

inline UA_String ua(const char* s) { return UA_STRING(const_cast<char*>(s)); }

// I test girano in piu' processi: il mutex evita che due server scelgano la stessa porta
// (su Windows open62541 la condividerebbe senza errori). Resta riservata fino all'uscita.
inline std::uint16_t candidatePort() {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    int len = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    closesocket(s);
    WSACleanup();
    return ntohs(a.sin_port);
}

inline std::uint16_t freePort() {
    for (;;) {
        const auto port = candidatePort();
        const HANDLE m = CreateMutexA(nullptr, FALSE, ("Local\\im_test_port_" + std::to_string(port)).c_str());
        if (m && GetLastError() != ERROR_ALREADY_EXISTS) return port;
        if (m) CloseHandle(m);
    }
}

struct ServerOptions {
    bool secureOnly = false;  // solo endpoint cifrati, con certificato generato all'avvio
    bool login = false;       // solo utente "monitor" con password "segreta"
    int maxNodesPerRead = 0;
    int channelLifetimeMs = 0;
};

// Server OPC UA reale (open62541) su localhost, con i nodi della macchina M01.
class OpcUaServer {
public:
    explicit OpcUaServer(ServerOptions o = {}, std::uint16_t port = freePort()) : port_(port) {
        server_ = UA_Server_new();
        auto* c = UA_Server_getConfig(server_);
        c->logging->clear = nullptr;
        c->logging->log = [](void*, UA_LogLevel, UA_LogCategory, const char*, va_list) {};
        UA_StatusCode code = UA_STATUSCODE_GOOD;
        if (o.secureOnly) {
            UA_ByteString key{}, certificate{};
            const UA_String subject[] = {ua("O=Test"), ua("CN=Test Server")}, names[] = {ua("DNS:localhost"), ua("URI:urn:test:server")};
            UA_UInt16 bits = 2048;
            UA_KeyValuePair pair{};
            pair.key = UA_QUALIFIEDNAME(0, const_cast<char*>("key-size-bits"));
            UA_Variant_setScalar(&pair.value, &bits, &UA_TYPES[UA_TYPES_UINT16]);
            UA_KeyValueMap parameters{1, &pair};
            code |= UA_CreateCertificate(c->logging, subject, 2, names, 2, UA_CERTIFICATEFORMAT_DER, &parameters, &key, &certificate);
            code |= UA_ServerConfig_setDefaultWithSecureSecurityPolicies(c, port, &certificate, &key, nullptr, 0, nullptr, 0, nullptr, 0);
            acceptAnyClient(c);
            // Come i server reali: senza cifratura si puo' solo chiedere l'elenco degli endpoint.
            code |= UA_ServerConfig_addSecurityPolicyNone(c, &certificate);
            c->securityPolicyNoneDiscoveryOnly = true;
            UA_String_clear(&c->applicationDescription.applicationUri);
            c->applicationDescription.applicationUri = UA_STRING_ALLOC("urn:test:server");
            UA_ByteString_clear(&key);
            UA_ByteString_clear(&certificate);
        } else {
            code |= UA_ServerConfig_setMinimal(c, port, nullptr);
        }
        if (o.login || o.secureOnly) {
            const UA_UsernamePasswordLogin user{ua("monitor"), ua("segreta")};
            if (c->accessControl.clear) c->accessControl.clear(&c->accessControl);
            code |= UA_AccessControl_default(c, !o.login, nullptr, 1, &user);
        }
        c->maxNodesPerRead = static_cast<UA_UInt32>(o.maxNodesPerRead);
        if (o.channelLifetimeMs) c->maxSecurityTokenLifetime = static_cast<UA_UInt32>(o.channelLifetimeMs);
        ns_ = UA_Server_addNamespace(server_, kNamespace);
        set<UA_Int32>("M01.Status", 0, UA_TYPES_INT32);
        set<UA_UInt32>("M01.Total", 0, UA_TYPES_UINT32);
        set<UA_UInt32>("M01.Good", 0, UA_TYPES_UINT32);
        set<UA_Float>("M01.Speed", 12.5f, UA_TYPES_FLOAT);
        set<UA_Double>("M01.Cycle", 4.8, UA_TYPES_DOUBLE);
        set<UA_Boolean>("M01.Jam", false, UA_TYPES_BOOLEAN);
        code |= UA_Server_run_startup(server_);
        if (code != UA_STATUSCODE_GOOD) throw std::runtime_error("avvio del server di prova non riuscito");
        thread_ = std::thread([this] {
            while (!stop_) {
                { std::lock_guard l(mutex_); UA_Server_run_iterate(server_, false); }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }
    ~OpcUaServer() {
        stop_ = true;
        thread_.join();
        UA_Server_run_shutdown(server_);
        UA_Server_delete(server_);
    }
    std::uint16_t port() const { return port_; }
    std::string url() const { return "opc.tcp://127.0.0.1:" + std::to_string(port_); }

    template <typename T>
    void set(const char* name, T value, int type) {
        UA_Variant v;
        UA_Variant_init(&v);
        UA_Variant_setScalar(&v, &value, &UA_TYPES[type]);
        write(name, v, UA_STATUSCODE_GOOD);
    }
    void setCodes(const char* name, std::vector<UA_UInt16> codes) {
        UA_Variant v;
        UA_Variant_init(&v);
        UA_Variant_setArray(&v, codes.data(), codes.size(), &UA_TYPES[UA_TYPES_UINT16]);
        write(name, v, UA_STATUSCODE_GOOD);
    }
    // Cartella con variabili numeriche "<nome>.<variabile>", come un blocco dati di un PLC.
    void addFolder(const char* name, const std::vector<std::string>& variables) {
        std::lock_guard l(mutex_);
        UA_ObjectAttributes a = UA_ObjectAttributes_default;
        a.displayName = UA_LOCALIZEDTEXT(const_cast<char*>(""), const_cast<char*>(name));
        const UA_NodeId folder = UA_NODEID_STRING(ns_, const_cast<char*>(name));
        EXPECT_EQ(UA_Server_addObjectNode(server_, folder, UA_NS0ID(OBJECTSFOLDER), UA_NS0ID(ORGANIZES), UA_QUALIFIEDNAME(ns_, const_cast<char*>(name)),
                                          UA_NS0ID(FOLDERTYPE), a, nullptr, nullptr), UA_STATUSCODE_GOOD);
        for (const auto& v : variables) {
            const std::string id = std::string(name) + "." + v;
            UA_VariableAttributes va = UA_VariableAttributes_default;
            UA_Int32 zero = 0;
            UA_Variant_setScalar(&va.value, &zero, &UA_TYPES[UA_TYPES_INT32]);
            va.displayName = UA_LOCALIZEDTEXT(const_cast<char*>(""), const_cast<char*>(v.c_str()));
            va.dataType = UA_TYPES[UA_TYPES_VARIANT].typeId;
            va.valueRank = UA_VALUERANK_ANY;
            EXPECT_EQ(UA_Server_addVariableNode(server_, UA_NODEID_STRING(ns_, const_cast<char*>(id.c_str())), folder, UA_NS0ID(HASCOMPONENT),
                                                UA_QUALIFIEDNAME(ns_, const_cast<char*>(v.c_str())), UA_NS0ID(BASEDATAVARIABLETYPE), va, nullptr, nullptr), UA_STATUSCODE_GOOD);
        }
    }
    void setBad(const char* name) {
        UA_Variant v;
        UA_Variant_init(&v);
        write(name, v, UA_STATUSCODE_BADDEVICEFAILURE);
    }

private:
    static void acceptAnyClient(UA_ServerConfig* c) {
        for (auto* g : {&c->secureChannelPKI, &c->sessionPKI}) {
            if (g->clear) g->clear(g);
            UA_CertificateGroup_AcceptAll(g);
        }
    }
    void write(const char* name, const UA_Variant& v, UA_StatusCode status) {
        std::lock_guard l(mutex_);
        const UA_NodeId id = UA_NODEID_STRING(ns_, const_cast<char*>(name));
        UA_NodeClass existing;
        if (UA_Server_readNodeClass(server_, id, &existing) != UA_STATUSCODE_GOOD) {
            UA_VariableAttributes a = UA_VariableAttributes_default;
            a.valueRank = UA_VALUERANK_ANY;
            a.dataType = UA_TYPES[UA_TYPES_VARIANT].typeId;
            a.value = v;
            UA_Server_addVariableNode(server_, id, UA_NS0ID(OBJECTSFOLDER), UA_NS0ID(ORGANIZES), UA_QUALIFIEDNAME(ns_, const_cast<char*>(name)),
                                      UA_NS0ID(BASEDATAVARIABLETYPE), a, nullptr, nullptr);
        }
        UA_DataValue d;
        UA_DataValue_init(&d);
        d.value = v;
        d.hasValue = v.type != nullptr;
        d.status = status;
        d.hasStatus = true;
        EXPECT_EQ(UA_Server_writeDataValue(server_, id, d), UA_STATUSCODE_GOOD) << name;
    }

    UA_Server* server_ = nullptr;
    std::uint16_t port_;
    UA_UInt16 ns_ = 0;
    std::mutex mutex_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

}  // namespace im::test
