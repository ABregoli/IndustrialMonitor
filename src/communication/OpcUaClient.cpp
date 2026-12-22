#include "communication/OpcUaClient.h"

#include <open62541/client.h>
#include <open62541/client_config_default.h>
#include <open62541/client_highlevel.h>
#include <open62541/plugin/certificategroup_default.h>
#include <open62541/plugin/create_certificate.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "core/Path.h"
#include "logging/Log.h"

namespace im {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<char>;

constexpr const char* kApplicationUri = "urn:industrialmonitor:client";

// ---- Conversioni e risorse di open62541 ------------------------------------

UA_String view(const std::string& s) { return {s.size(), reinterpret_cast<UA_Byte*>(const_cast<char*>(s.data()))}; }
UA_ByteString view(const Bytes& b) { return {b.size(), reinterpret_cast<UA_Byte*>(const_cast<char*>(b.data()))}; }
Bytes toBytes(const UA_ByteString& b) { return b.length ? Bytes(b.data, b.data + b.length) : Bytes(); }

void assign(UA_String& target, const std::string& value) {
    UA_String_clear(&target);
    const UA_String source = view(value);
    if (UA_String_copy(&source, &target) != UA_STATUSCODE_GOOD) throw std::bad_alloc();
}

void check(UA_StatusCode code, const std::string& what) {
    if (code != UA_STATUSCODE_GOOD) throw std::runtime_error("OPC UA: " + what + " (" + UA_StatusCode_name(code) + ")");
}

struct ClientDeleter { void operator()(UA_Client* c) const { UA_Client_delete(c); } };
using ClientPtr = std::unique_ptr<UA_Client, ClientDeleter>;

template <typename T>
struct Scoped {  // valore di open62541 liberato all'uscita dal blocco
    explicit Scoped(int type) : type_(&UA_TYPES[type]) { UA_init(&value, type_); }
    ~Scoped() { UA_clear(&value, type_); }
    Scoped(const Scoped&) = delete;
    Scoped& operator=(const Scoped&) = delete;
    T value;

private:
    const UA_DataType* type_;
};

// I messaggi della libreria vanno solo nel log di dettaglio: molti avvisi sono
// normali a ogni connessione. Gli errori veri arrivano dai codici di stato.
void writeLog(void*, UA_LogLevel level, UA_LogCategory, const char* format, va_list args) {
    if (level < UA_LOGLEVEL_INFO) return;
    char buffer[512];
    UA_String out{sizeof buffer, reinterpret_cast<UA_Byte*>(buffer)};
    UA_String_vformat(&out, format, args);
    log::debug("opcua", "{}", std::string_view(buffer, std::min(out.length, sizeof buffer)));
}
UA_Logger uaLogger{writeLog, nullptr, nullptr};

// ---- Certificati -------------------------------------------------------------

Bytes readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("OPC UA: file non leggibile " + pathToUtf8(p));
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

void writeFile(const fs::path& p, const UA_ByteString& data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data), static_cast<std::streamsize>(data.length));
    out.close();
    if (!out) throw std::runtime_error("OPC UA: file non scrivibile " + pathToUtf8(p));
}

std::vector<Bytes> readFolder(const fs::path& dir) {
    fs::create_directories(dir);
    std::vector<Bytes> out;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.is_regular_file()) out.push_back(readFile(entry.path()));
    return out;
}

struct Identity { Bytes certificate, key; };

Identity ownIdentity(const fs::path& pki) {
    const auto certificatePath = pki / "own" / "cert.der", keyPath = pki / "own" / "key.der";
    const bool hasCertificate = fs::exists(certificatePath), hasKey = fs::exists(keyPath);
    if (hasCertificate != hasKey) throw std::runtime_error("OPC UA: in " + pathToUtf8(pki / "own") + " servono sia cert.der sia key.der");
    if (!hasCertificate) {
        const std::string subjects[] = {"O=Industrial Monitor", "CN=Industrial Monitor"};
        const std::string names[] = {"DNS:localhost", std::string("URI:") + kApplicationUri};
        const UA_String subject[] = {view(subjects[0]), view(subjects[1])}, alternative[] = {view(names[0]), view(names[1])};
        UA_UInt16 bits = 2048, days = 3650;
        UA_KeyValuePair pairs[2]{};
        pairs[0].key = UA_QUALIFIEDNAME(0, const_cast<char*>("key-size-bits"));
        UA_Variant_setScalar(&pairs[0].value, &bits, &UA_TYPES[UA_TYPES_UINT16]);
        pairs[1].key = UA_QUALIFIEDNAME(0, const_cast<char*>("expires-in-days"));
        UA_Variant_setScalar(&pairs[1].value, &days, &UA_TYPES[UA_TYPES_UINT16]);
        UA_KeyValueMap parameters{2, pairs};
        Scoped<UA_ByteString> key(UA_TYPES_BYTESTRING), certificate(UA_TYPES_BYTESTRING);
        check(UA_CreateCertificate(&uaLogger, subject, 2, alternative, 2, UA_CERTIFICATEFORMAT_DER, &parameters, &key.value, &certificate.value),
              "creazione del certificato non riuscita");
        writeFile(keyPath, key.value);
        writeFile(certificatePath, certificate.value);
        log::info("opcua", "creato il certificato del client file={}", pathToUtf8(certificatePath));
    }
    return {readFile(certificatePath), readFile(keyPath)};
}

// Esito della verifica del certificato durante la connessione in corso: la libreria
// lo scrive solo nel log e restituisce un generico BadNotConnected.
struct Rejection { UA_StatusCode code = UA_STATUSCODE_GOOD; Bytes certificate; };
thread_local Rejection rejection;
using VerifyFunction = decltype(UA_CertificateGroup::verifyCertificate);
thread_local VerifyFunction libraryVerify = nullptr;

UA_StatusCode verifyAndRecord(UA_CertificateGroup* group, const UA_ByteString* certificate) {
    const auto code = libraryVerify(group, certificate);
    if (code != UA_STATUSCODE_GOOD) rejection = {code, toBytes(*certificate)};
    return code;
}

// Accetta solo i server presenti in trusted (o firmati da una CA presente li').
// Con la cartella vuota nessun server e' attendibile.
void configureTrust(UA_ClientConfig& c, const fs::path& pki) {
    const auto trusted = readFolder(pki / "trusted"), issuers = readFolder(pki / "issuers"), crls = readFolder(pki / "crl");
    const auto views = [](const std::vector<Bytes>& v) {
        std::vector<UA_ByteString> out;
        for (const auto& b : v) out.push_back(view(b));
        return out;
    };
    auto trustedViews = views(trusted), issuerViews = views(issuers), crlViews = views(crls);
    UA_TrustListDataType list;
    UA_TrustListDataType_init(&list);
    list.specifiedLists = UA_TRUSTLISTMASKS_TRUSTEDCERTIFICATES | UA_TRUSTLISTMASKS_ISSUERCERTIFICATES | UA_TRUSTLISTMASKS_TRUSTEDCRLS;
    list.trustedCertificates = trustedViews.data();
    list.trustedCertificatesSize = trustedViews.size();
    list.issuerCertificates = issuerViews.data();
    list.issuerCertificatesSize = issuerViews.size();
    list.trustedCrls = crlViews.data();
    list.trustedCrlsSize = crlViews.size();
    if (c.certificateVerification.clear) c.certificateVerification.clear(&c.certificateVerification);
    UA_NodeId group = UA_NS0ID(SERVERCONFIGURATION_CERTIFICATEGROUPS_DEFAULTAPPLICATIONGROUP);
    check(UA_CertificateGroup_Memorystore(&c.certificateVerification, &group, &list, &uaLogger, nullptr), "certificati attendibili non validi");
    libraryVerify = c.certificateVerification.verifyCertificate;
    c.certificateVerification.verifyCertificate = verifyAndRecord;
}

ClientPtr makeClient(int timeoutMs) {
    UA_ClientConfig c{};
    c.logging = &uaLogger;
    if (const auto code = UA_ClientConfig_setDefault(&c); code != UA_STATUSCODE_GOOD) {
        UA_ClientConfig_clear(&c);
        check(code, "configurazione del client non riuscita");
    }
    c.timeout = static_cast<UA_UInt32>(timeoutMs);
    c.noNewSession = true;
    ClientPtr client(UA_Client_newWithConfig(&c));
    if (!client) throw std::bad_alloc();
    return client;
}

// ---- Valori ------------------------------------------------------------------

template <typename T>
void append(const UA_Variant& v, std::vector<double>& out) {
    const std::size_t n = UA_Variant_isScalar(&v) ? 1 : v.arrayLength;
    const auto* data = static_cast<const T*>(v.data);
    for (std::size_t i = 0; i < n; ++i) out.push_back(static_cast<double>(data[i]));
}

OpcUaClient::Value convert(const UA_DataValue& d) {
    OpcUaClient::Value out;
    // Anche la qualita' "Uncertain" e' scartata: di norma indica un valore vecchio.
    if (d.hasStatus && !UA_StatusCode_isGood(d.status)) { out.error = UA_StatusCode_name(d.status); return out; }
    if (!d.hasValue || !d.value.type) { out.error = "valore assente"; return out; }
    switch (d.value.type->typeKind) {
        case UA_DATATYPEKIND_BOOLEAN: append<UA_Boolean>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_SBYTE: append<UA_SByte>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_BYTE: append<UA_Byte>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_INT16: append<UA_Int16>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_UINT16: append<UA_UInt16>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_ENUM:
        case UA_DATATYPEKIND_INT32: append<UA_Int32>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_UINT32: append<UA_UInt32>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_INT64: append<UA_Int64>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_UINT64: append<UA_UInt64>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_FLOAT: append<UA_Float>(d.value, out.numbers); break;
        case UA_DATATYPEKIND_DOUBLE: append<UA_Double>(d.value, out.numbers); break;
        default: out.error = "tipo non numerico"; return out;
    }
    if (std::any_of(out.numbers.begin(), out.numbers.end(), [](double v) { return !std::isfinite(v); })) out = {{}, "valore non finito"};
    return out;
}
}  // namespace

// ---- Client ------------------------------------------------------------------

struct OpcUaClient::Impl {
    std::string url;
    Options options;
    ClientPtr client;
    std::vector<UA_NodeId> nodes;
    std::vector<std::size_t> positions;  // posizione di ogni nodo nel risultato: i nodi vuoti non si leggono
    std::size_t resultSize = 0;
    std::size_t chunk = 100;  // nodi per richiesta; ridotto se il server ne accetta meno

    ~Impl() { close(); }

    void close() {
        client.reset();
        for (auto& n : nodes) UA_NodeId_clear(&n);
        nodes.clear();
        positions.clear();
    }

    void secure(UA_ClientConfig& c) const {
        const bool plain = options.securityMode == "None";
        c.securityMode = plain ? UA_MESSAGESECURITYMODE_NONE : options.securityMode == "Sign" ? UA_MESSAGESECURITYMODE_SIGN : UA_MESSAGESECURITYMODE_SIGNANDENCRYPT;
        const std::string policies = "http://opcfoundation.org/UA/SecurityPolicy#";
        assign(c.securityPolicyUri, policies + (plain ? "None" : options.securityPolicy));
        if (!options.username.empty()) {
            check(UA_ClientConfig_setAuthenticationUsername(&c, options.username.c_str(), options.password.c_str()), "credenziali non valide");
            // Senza un canale cifrato la password viaggia solo se cifrata a parte.
            if (options.securityMode != "SignAndEncrypt") assign(c.authSecurityPolicyUri, policies + options.securityPolicy);
        }
        if (plain && options.username.empty()) return;

        const auto pki = pathFromUtf8(options.pkiDirectory);
        configureTrust(c, pki);
        const Identity own = ownIdentity(pki);
        assign(c.clientDescription.applicationUri, kApplicationUri);
        check(UA_ClientConfig_setDefaultEncryption(&c, view(own.certificate), view(own.key), nullptr, 0, nullptr, 0), "certificato del client non utilizzabile");
    }

    // Salva il certificato rifiutato, che l'utente puo' controllare e spostare in trusted.
    std::string saveRejected() const {
        std::string name;
        for (const char ch : url.substr(url.find("//") + 2)) name += std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-' ? ch : '_';
        const auto path = pathFromUtf8(options.pkiDirectory) / "rejected" / (name + ".der");
        writeFile(path, view(rejection.certificate));
        return pathToUtf8(path);
    }

    UA_NodeId resolve(const std::string& text) const {
        std::string plain = text;
        if (text.starts_with("nsu=")) {
            const auto end = text.find(';');
            const std::string uri = text.substr(4, end - 4);
            UA_UInt16 index = 0;
            if (UA_Client_getNamespaceIndex(client.get(), view(uri), &index) != UA_STATUSCODE_GOOD)
                throw std::runtime_error("OPC UA: namespace '" + uri + "' assente sul server " + url);
            plain = "ns=" + std::to_string(index) + text.substr(end);
        }
        UA_NodeId id;
        check(UA_NodeId_parse(&id, view(plain)), "nodo '" + text + "' non valido");
        return id;
    }
};

OpcUaClient::OpcUaClient(std::string endpointUrl, Options options) : impl_(std::make_unique<Impl>()) {
    impl_->url = std::move(endpointUrl);
    impl_->options = std::move(options);
}

OpcUaClient::~OpcUaClient() = default;

void OpcUaClient::close() { impl_->close(); }
bool OpcUaClient::connected() const { return impl_->client != nullptr; }

void OpcUaClient::connect(const std::vector<std::string>& nodes) {
    close();
    auto& i = *impl_;
    try {
        i.client = makeClient(i.options.timeoutMs);
        i.secure(*UA_Client_getConfig(i.client.get()));
        rejection = {};
        const auto code = UA_Client_connect(i.client.get(), i.url.c_str());
        if (code != UA_STATUSCODE_GOOD && rejection.code != UA_STATUSCODE_GOOD)
            check(rejection.code, "certificato del server " + i.url + " non accettato; verificare il file " + i.saveRejected() + " e spostarlo nella cartella trusted");
        check(code, "connessione non riuscita a " + i.url);
        // Da qui la riconnessione e' governata dal provider. Prima no: la libreria
        // richiude il canale da se' per passare dalla ricerca dell'endpoint a quello cifrato.
        UA_Client_getConfig(i.client.get())->noReconnect = true;
        i.resultSize = nodes.size();
        for (std::size_t n = 0; n < nodes.size(); ++n) {
            if (nodes[n].empty()) continue;
            i.nodes.push_back(i.resolve(nodes[n]));
            i.positions.push_back(n);
        }
    } catch (...) {
        close();
        throw;
    }
}

std::vector<OpcUaClient::Value> OpcUaClient::read() {
    auto& i = *impl_;
    if (!i.client) throw std::runtime_error("OPC UA: non connesso");
    std::vector<Value> out(i.resultSize, Value{{}, "nodo non configurato"});
    std::size_t done = 0;
    while (done < i.nodes.size()) {
        const std::size_t count = std::min(i.chunk, i.nodes.size() - done);
        std::vector<UA_ReadValueId> ids(count);
        for (std::size_t k = 0; k < count; ++k) {
            UA_ReadValueId_init(&ids[k]);
            ids[k].nodeId = i.nodes[done + k];
            ids[k].attributeId = UA_ATTRIBUTEID_VALUE;
        }
        UA_ReadRequest request;  // fa riferimento a `ids`: non va liberata
        UA_ReadRequest_init(&request);
        request.timestampsToReturn = UA_TIMESTAMPSTORETURN_NEITHER;
        request.nodesToRead = ids.data();
        request.nodesToReadSize = count;
        Scoped<UA_ReadResponse> response(UA_TYPES_READRESPONSE);
        response.value = UA_Client_Service_read(i.client.get(), request);
        const auto code = response.value.responseHeader.serviceResult;
        if (code == UA_STATUSCODE_BADTOOMANYOPERATIONS && count > 1) { i.chunk = count / 2; continue; }
        if (code != UA_STATUSCODE_GOOD || response.value.resultsSize != count) {
            close();
            check(code, "lettura non riuscita da " + i.url);
            throw std::runtime_error("OPC UA: risposta incoerente da " + i.url);
        }
        for (std::size_t k = 0; k < count; ++k) out[i.positions[done + k]] = convert(response.value.results[k]);
        done += count;
    }
    return out;
}

bool OpcUaClient::validNode(const std::string& node) {
    std::string plain = node;
    if (node.starts_with("nsu=")) {
        const auto end = node.find(';');
        if (end == std::string::npos || end == 4) return false;
        plain = "ns=1" + node.substr(end);
    }
    Scoped<UA_NodeId> id(UA_TYPES_NODEID);
    return !plain.empty() && UA_NodeId_parse(&id.value, view(plain)) == UA_STATUSCODE_GOOD && !UA_NodeId_isNull(&id.value);
}

}  // namespace im
