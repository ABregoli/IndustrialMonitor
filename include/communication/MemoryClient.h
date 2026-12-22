#pragma once
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "communication/PlcClient.h"

namespace im {

// Base dei PLC letti per indirizzo di memoria invece che per nome (Modbus, S7).
// Raggruppa le variabili vicine in poche richieste e ne decodifica il valore.
//
// Dopo l'indirizzo si possono indicare il tipo (INT, UINT, DINT, UDINT, REAL) e
// quanti valori consecutivi leggere: "%MW100:DINT", "DB1.DBW20:8".
// Senza tipo il valore e' intero senza segno.
class MemoryClient : public PlcClient {
public:
    void connect(const std::vector<std::string>& nodes) final;
    void close() final;
    bool connected() const final { return open_; }
    std::vector<Value> read() final;
    std::vector<Value> read(const std::vector<std::string>& nodes) final;
    std::vector<Node> browse(const std::string& parent) final;

    enum class Type { U8, U16, S16, U32, S32, F32 };
    struct Address {
        int area = 0, block = 0, start = 0;  // in unita' dell'area: byte, parole o bit
        Type type = Type::U16;
        int count = 1;
        int bit = -1;  // bit da estrarre, -1 = valore intero
    };
    struct Url { std::string host; int port = 0; std::string path; };

protected:
    // Il PLC risponde ma rifiuta la richiesta: il collegamento resta valido.
    struct Denied : std::runtime_error {
        Denied(const std::string& what, bool address) : std::runtime_error(what), address(address) {}
        bool address;  // vero = colpa dell'indirizzo, quindi una parte puo' essere leggibile
    };
    struct Layout { int unitBytes = 1, maxUnits = 200, maxGap = 16; };

    MemoryClient(const char* name, const char* category, bool lowWordFirst) : name_(name), category_(category), lowWordFirst_(lowWordFirst) {}

    virtual void openLink() = 0;
    virtual void closeLink() = 0;
    virtual std::string where() const = 0;
    virtual std::optional<Address> parse(const std::string& node) const = 0;
    virtual Layout layout(int area) const = 0;
    virtual std::string fetch(int area, int block, int start, int units) = 0;  // byte come arrivano dal PLC; lancia Denied
    virtual std::vector<Node> children(const std::string& parent) = 0;

    // ":DINT", ":8", ":REAL:4". Falso se scritto male.
    static bool parseSuffix(std::string_view suffix, Address& a);
    static bool parseNumber(std::string_view& s, int max, int& out);  // consuma le cifre iniziali
    static std::optional<Url> parseUrl(const std::string& url, std::string_view scheme, int defaultPort);
    static int bytesOf(Type t);
    // Suddivide un elenco lungo in cartelle da kPage voci. Identificatori: "chiave|" e "chiave|prima voce".
    static std::vector<Node> pages(const std::string& key, int from, int total, const std::function<std::string(int)>& id);
    static constexpr int kPage = 100;

private:
    struct Range { std::vector<std::size_t> items; };  // ordinate per indirizzo, stessa area e blocco
    struct Plan {
        std::vector<std::string> nodes;
        std::vector<std::optional<Address>> addresses;
        std::vector<Range> ranges;
    };
    Plan plan(const std::vector<std::string>& nodes) const;
    std::vector<Value> run(const Plan& p);
    void load(const Plan& p, const std::size_t* items, std::size_t n, std::vector<Value>& out);
    int unitsOf(const Address& a) const;
    Value decode(const Address& a, std::string_view bytes) const;

    const char *name_, *category_;
    bool lowWordFirst_, open_ = false;
    Plan scan_, occasional_;
};

}  // namespace im
