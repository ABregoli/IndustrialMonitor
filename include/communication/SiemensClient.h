#pragma once
#include "communication/MemoryClient.h"

namespace im {

// PLC Siemens S7-300, 400, 1200 e 1500 letti con snap7 (protocollo S7, porta 102).
// Su S7-1200/1500 va permesso l'accesso PUT/GET e i DB devono avere l'accesso
// ottimizzato disattivato.
//
// Indirizzo: s7://host[:porta][/rack,slot]. Senza rack e slot si provano gli slot
// 1, 2 e 0 del rack 0. Variabili: "DB1.DBW10", "DB1.DBD4:REAL", "DB1.DBX0.3",
// "DB1.DBB2", "MW20", "M0.1", e allo stesso modo I e Q (anche E e A).
class SiemensClient : public MemoryClient {
public:
    SiemensClient(const std::string& url, int timeoutMs);
    ~SiemensClient() override;
    SiemensClient(const SiemensClient&) = delete;
    SiemensClient& operator=(const SiemensClient&) = delete;
    static bool validEndpoint(const std::string& url);
    static bool validNode(const std::string& node) { return address(node).has_value(); }

protected:
    void openLink() override;
    void closeLink() override;
    std::string where() const override { return url_; }
    std::optional<Address> parse(const std::string& node) const override { return address(node); }
    Layout layout(int) const override { return {1, 200, 16}; }  // sta in una risposta anche con i PLC piu' piccoli
    std::string fetch(int area, int block, int start, int units) override;
    std::vector<Node> children(const std::string& parent) override;

private:
    struct Target { std::string host; std::uint16_t port = 102; int rack = 0, slot = -1; };  // slot -1 = da trovare
    static std::optional<Target> target(const std::string& url);
    static std::optional<Address> address(const std::string& node);
    void check(int code);  // lancia se `code` e' un errore
    std::vector<int> dataBlocks();
    int areaSize(int area, int block);

    std::string url_;
    Target target_;
    int timeoutMs_;
    std::uintptr_t client_ = 0;
    std::string buffer_;
};

}  // namespace im
