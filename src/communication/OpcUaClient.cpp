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

struct NodeIds {
    std::vector<UA_NodeId> items;
    NodeIds() = default;
    ~NodeIds() { for (auto& n : items) UA_NodeId_clear(&n); }
    NodeIds(const NodeIds&) = delete;
    NodeIds& operator=(const NodeIds&) = delete;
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
// Puntatore e non oggetto: un thread_local con distruttore viene creato ed eliminato in ogni
// thread, anche di sistema, e in Debug andava in errore alla chiusura del processo.
thread_local Rejection* rejection = nullptr;
using VerifyFunction = decltype(UA_CertificateGroup::verifyCertificate);
thread_local VerifyFunction libraryVerify = nullptr;

UA_StatusCode verifyAndRecord(UA_CertificateGroup* group, const UA_ByteString* certificate) {
    const auto code = libraryVerify(group, certificate);
    if (code != UA_STATUSCODE_GOOD && rejection) *rejection = {code, toBytes(*certificate)};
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
        default: out.error = OpcUaClient::kNotNumeric; return out;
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

    std::vector<std::string> namespaces;  // letti alla prima esplorazione

    ~Impl() { close(); }

    void close() {
        client.reset();
        for (auto& n : nodes) UA_NodeId_clear(&n);
        nodes.clear();
        positions.clear();
        namespaces.clear();
    }

    // Legge i nodi indicati, a gruppi. Se il collegamento cade lo chiude e lancia.
    std::vector<Value> readIds(const std::vector<UA_NodeId>& ids_) {
        std::vector<Value> out;
        std::size_t done = 0;
        while (done < ids_.size()) {
            const std::size_t count = std::min(chunk, ids_.size() - done);
            std::vector<UA_ReadValueId> ids(count);
            for (std::size_t k = 0; k < count; ++k) {
                UA_ReadValueId_init(&ids[k]);
                ids[k].nodeId = ids_[done + k];
                ids[k].attributeId = UA_ATTRIBUTEID_VALUE;
            }
            UA_ReadRequest request;  // fa riferimento a `ids`: non va liberata
            UA_ReadRequest_init(&request);
            request.timestampsToReturn = UA_TIMESTAMPSTORETURN_NEITHER;
            request.nodesToRead = ids.data();
            request.nodesToReadSize = count;
            Scoped<UA_ReadResponse> response(UA_TYPES_READRESPONSE);
            response.value = UA_Client_Service_read(client.get(), request);
            const auto code = response.value.responseHeader.serviceResult;
            if (code == UA_STATUSCODE_BADTOOMANYOPERATIONS && count > 1) { chunk = count / 2; continue; }
            if (code != UA_STATUSCODE_GOOD || response.value.resultsSize != count) {
                close();
                check(code, "lettura non riuscita da " + url);
                throw std::runtime_error("OPC UA: risposta incoerente da " + url);
            }
            for (std::size_t k = 0; k < count; ++k) out.push_back(convert(response.value.results[k]));
            done += count;
        }
        return out;
    }

    // Scrive l'identificatore con l'URI del namespace, che resta valido se cambia la numerazione.
    std::string describe(const UA_NodeId& id) {
        Scoped<UA_String> text(UA_TYPES_STRING);
        check(UA_NodeId_print(&id, &text.value), "identificatore di nodo non valido");
        const std::string plain(reinterpret_cast<const char*>(text.value.data), text.value.length);
        if (id.namespaceIndex == 0 || id.namespaceIndex >= namespaces.size()) return plain;
        const std::string& uri = namespaces[id.namespaceIndex];
        const auto end = plain.find(';');
        return uri.empty() || uri.find(';') != std::string::npos || end == std::string::npos ? plain : "nsu=" + uri + plain.substr(end);
    }

    void loadNamespaces() {
        if (!namespaces.empty()) return;
        Scoped<UA_Variant> v(UA_TYPES_VARIANT);
        check(UA_Client_readValueAttribute(client.get(), UA_NS0ID(SERVER_NAMESPACEARRAY), &v.value), "elenco dei namespace non leggibile da " + url);
        if (!UA_Variant_hasArrayType(&v.value, &UA_TYPES[UA_TYPES_STRING])) throw std::runtime_error("OPC UA: elenco dei namespace non valido");
        const auto* items = static_cast<const UA_String*>(v.value.data);
        for (std::size_t n = 0; n < v.value.arrayLength; ++n) namespaces.emplace_back(reinterpret_cast<const char*>(items[n].data), items[n].length);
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
    std::string saveRejected(const Bytes& certificate) const {
        std::string name;
        for (const char ch : url.substr(url.find("//") + 2)) name += std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-' ? ch : '_';
        const auto path = pathFromUtf8(options.pkiDirectory) / "rejected" / (name + ".der");
        writeFile(path, view(certificate));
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
        Rejection rejected;
        rejection = &rejected;
        const auto code = UA_Client_connect(i.client.get(), i.url.c_str());
        rejection = nullptr;
        if (code != UA_STATUSCODE_GOOD && rejected.code != UA_STATUSCODE_GOOD)
            check(rejected.code, "certificato del server " + i.url + " non accettato; verificare il file " + i.saveRejected(rejected.certificate) + " e spostarlo nella cartella trusted");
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
    auto values = i.readIds(i.nodes);
    for (std::size_t k = 0; k < values.size(); ++k) out[i.positions[k]] = std::move(values[k]);
    return out;
}

std::vector<OpcUaClient::Value> OpcUaClient::read(const std::vector<std::string>& nodes) {
    auto& i = *impl_;
    if (!i.client) throw std::runtime_error("OPC UA: non connesso");
    std::vector<Value> out(nodes.size(), Value{{}, "nodo non configurato"});
    NodeIds ids;
    std::vector<std::size_t> positions;
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        if (nodes[n].empty()) continue;
        try {
            if (!validNode(nodes[n])) throw std::runtime_error("nodo non valido");
            ids.items.push_back(i.resolve(nodes[n]));
            positions.push_back(n);
        } catch (const std::exception& e) {
            out[n].error = e.what();
        }
    }
    auto values = i.readIds(ids.items);
    for (std::size_t k = 0; k < values.size(); ++k) out[positions[k]] = std::move(values[k]);
    return out;
}

std::vector<OpcUaClient::Node> OpcUaClient::browse(const std::string& parent) {
    auto& i = *impl_;
    if (!i.client) throw std::runtime_error("OPC UA: non connesso");
    if (!parent.empty() && !validNode(parent)) throw std::runtime_error("OPC UA: nodo '" + parent + "' non valido");
    std::vector<Node> out;
    NodeIds ids;
    std::vector<std::size_t> positions;
    try {
        i.loadNamespaces();
        NodeIds root;
        if (!parent.empty()) root.items.push_back(i.resolve(parent));
        const auto collect = [&](const UA_BrowseResult& r) {
            check(r.statusCode, "esplorazione non riuscita di " + (parent.empty() ? i.url : parent));
            for (std::size_t k = 0; k < r.referencesSize && out.size() < kMaxChildren; ++k) {
                const auto& ref = r.references[k];
                // I nodi del namespace 0 descrivono il server stesso, non la macchina.
                if (ref.nodeId.serverIndex != 0 || ref.nodeId.nodeId.namespaceIndex == 0) continue;
                const UA_String& label = ref.displayName.text.length ? ref.displayName.text : ref.browseName.name;
                Node n;
                n.id = i.describe(ref.nodeId.nodeId);
                n.name = label.length ? std::string(reinterpret_cast<const char*>(label.data), label.length) : n.id;
                n.variable = ref.nodeClass == UA_NODECLASS_VARIABLE;
                // Lo stesso nodo puo' comparire con piu' riferimenti.
                if (std::any_of(out.begin(), out.end(), [&](const Node& o) { return o.id == n.id; })) continue;
                if (n.variable) {
                    UA_NodeId copy;
                    check(UA_NodeId_copy(&ref.nodeId.nodeId, &copy), "memoria insufficiente");
                    ids.items.push_back(copy);
                    positions.push_back(out.size());
                }
                out.push_back(std::move(n));
            }
        };

        UA_BrowseDescription what;
        UA_BrowseDescription_init(&what);
        what.nodeId = parent.empty() ? UA_NS0ID(OBJECTSFOLDER) : root.items[0];
        what.browseDirection = UA_BROWSEDIRECTION_FORWARD;
        what.referenceTypeId = UA_NS0ID(HIERARCHICALREFERENCES);
        what.includeSubtypes = true;
        what.nodeClassMask = UA_NODECLASS_OBJECT | UA_NODECLASS_VARIABLE;
        what.resultMask = UA_BROWSERESULTMASK_ALL;
        UA_BrowseRequest request;  // fa riferimento a `what`: non va liberata
        UA_BrowseRequest_init(&request);
        request.nodesToBrowse = &what;
        request.nodesToBrowseSize = 1;
        request.requestedMaxReferencesPerNode = 500;
        UA_ByteString next = UA_BYTESTRING_NULL;
        {
            Scoped<UA_BrowseResponse> r(UA_TYPES_BROWSERESPONSE);
            r.value = UA_Client_Service_browse(i.client.get(), request);
            check(r.value.responseHeader.serviceResult, "esplorazione non riuscita di " + i.url);
            if (r.value.resultsSize != 1) throw std::runtime_error("OPC UA: risposta incoerente da " + i.url);
            collect(r.value.results[0]);
            check(UA_ByteString_copy(&r.value.results[0].continuationPoint, &next), "memoria insufficiente");
        }
        while (next.length > 0) {
            UA_BrowseNextRequest more;
            UA_BrowseNextRequest_init(&more);
            more.releaseContinuationPoints = out.size() >= kMaxChildren;  // elenco troncato: il server libera le risorse
            more.continuationPoints = &next;
            more.continuationPointsSize = 1;
            Scoped<UA_BrowseNextResponse> r(UA_TYPES_BROWSENEXTRESPONSE);
            r.value = UA_Client_Service_browseNext(i.client.get(), more);
            UA_ByteString_clear(&next);
            check(r.value.responseHeader.serviceResult, "esplorazione non riuscita di " + i.url);
            if (more.releaseContinuationPoints) break;
            if (r.value.resultsSize != 1) throw std::runtime_error("OPC UA: risposta incoerente da " + i.url);
            collect(r.value.results[0]);
            check(UA_ByteString_copy(&r.value.results[0].continuationPoint, &next), "memoria insufficiente");
        }
    } catch (...) {
        close();  // la prossima richiesta riparte da un collegamento nuovo
        throw;
    }
    auto values = i.readIds(ids.items);
    for (std::size_t k = 0; k < values.size(); ++k) out[positions[k]].value = std::move(values[k]);
    std::sort(out.begin(), out.end(), [](const Node& a, const Node& b) { return a.variable != b.variable ? !a.variable : a.name < b.name; });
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
