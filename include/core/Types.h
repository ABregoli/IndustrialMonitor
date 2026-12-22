#pragma once
// Tipi di dominio condivisi da tutti i moduli. Nessuna dipendenza da GUI o database.
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace im {

using TimeMs = std::int64_t;  // millisecondi dall'epoch Unix (UTC)

enum class RunMode { Simulation, Live };

enum class MachineStatus : int { Running, Stopped, Alarm, Warning, Maintenance, Offline };
inline constexpr int kStatusCount = 6;

enum class StopReason : int { None, MicroStop, MaterialShortage, Setup, OperatorAbsent, AlarmStop, Maintenance, CommunicationLoss };
inline constexpr int kStopReasonCount = 8;

enum class AlarmSeverity : int { Critical, High, Medium, Low, Information };
inline constexpr int kSeverityCount = 5;

enum class AlarmState : int { Unacknowledged, Acknowledged, Resolved };

std::string_view toString(RunMode mode);
std::string_view toString(MachineStatus status);
std::string_view toString(StopReason reason);
std::string_view toString(AlarmSeverity severity);
std::string_view toString(AlarmState state);

// Parametri di calcolo OEE, configurabili per ogni macchina.
struct OeeParameters {
    double idealCycleSec = 10.0;
    double targetOee = 0.85;
    double targetAvailability = 0.90;
    double targetPerformance = 0.95;
    double targetQuality = 0.98;
    bool capPerformance = true;        // limita Performance al 100%
    bool maintenanceIsPlanned = true;  // la manutenzione non consuma tempo pianificato
    bool offlineIsDowntime = false;    // se falso, i dati mancanti sono esclusi dal calcolo
    bool warningIsOperating = true;    // WARNING conta come tempo operativo
};

struct SimulationProfile {
    double speedRatio = 0.92;
    double scrapRate = 0.02;
    double alarmMtbfMin = 120.0;
    double microStopMtbfMin = 25.0;
};

struct ModbusMapping {
    std::string host = "127.0.0.1";
    std::uint16_t port = 502;
    std::uint8_t unitId = 1;
    std::uint16_t baseRegister = 0;
};

// Nodo o tag booleano o numerico associato a un codice di allarme. Con code = 0 e' il
// nodo stesso a contenere il codice (o un vettore di codici) attivo.
struct PlcAlarmNode {
    std::string node;
    int code = 0;
};

// Variabili di un PLC che forniscono i dati della macchina: nodi OPC UA
// ("ns=2;s=Nome", "nsu=uri;s=Nome"), tag EtherNet/IP ("Pressa.Stato") o indirizzi di
// memoria Schneider ("%MW100") e Siemens ("DB1.DBW10"), secondo l'indirizzo. Stringa vuota = dato non disponibile sul PLC.
struct PlcMapping {
    std::string endpointUrl;  // lo schema indica il protocollo, vedi kPlcProtocols
    std::string status, reason;
    std::string total, good, scrap;
    std::string speed, cycle;
    std::vector<PlcAlarmNode> alarms;
    std::map<int, MachineStatus> statusMap;  // vuota = codifica di MachineStatus
};

// Una mappatura per protocollo: cambiando protocollo le altre restano pronte.
struct PlcMappings {
    PlcMapping opcua, ethernetIp, schneider, siemens;
};

struct PlcProtocol {
    const char* id;       // campo "protocol" di machines.json
    const char* label;
    const char* section;  // mappatura in machines.json e categoria nel log
    const char* scheme;
    PlcMapping PlcMappings::* mapping;
};
inline constexpr std::array<PlcProtocol, 4> kPlcProtocols{{{"opc_ua", "OPC UA", "opcua", "opc.tcp://", &PlcMappings::opcua},
                                                          {"ethernet_ip", "EtherNet/IP", "ethernetip", "eip://", &PlcMappings::ethernetIp},
                                                          {"schneider_modbus", "Schneider Modbus", "schneider", "modbus://", &PlcMappings::schneider},
                                                          {"siemens_s7", "Siemens S7", "s7", "s7://", &PlcMappings::siemens}}};
// Indice in kPlcProtocols, -1 se nessuno.
inline int plcProtocolIndex(std::string_view id) {
    for (std::size_t i = 0; i < kPlcProtocols.size(); ++i) if (id == kPlcProtocols[i].id) return static_cast<int>(i);
    return -1;
}
inline int plcProtocolOfUrl(std::string_view url) {
    for (std::size_t i = 0; i < kPlcProtocols.size(); ++i) if (url.starts_with(kPlcProtocols[i].scheme)) return static_cast<int>(i);
    return -1;
}

struct MachineConfig : PlcMappings {
    int id = 0;
    std::string code;
    std::string name;
    std::string description;
    int lineId = 0;
    int shiftTarget = 0;  // pezzi per turno
    OeeParameters oee;
    SimulationProfile simulation;
    std::string protocol;  // vuoto = protocollo predefinito di application.json
    ModbusMapping modbus;   // protocollo "modbus_tcp", a registri fissi
};

struct LineConfig {
    int id = 0;
    std::string name;
    std::string description;
};

struct ShiftBreak {
    int startMin = 0;
    int minutes = 0;
};

struct ShiftConfig {
    int id = 0;
    std::string name;
    int startMin = 0;
    int endMin = 0;             // <= startMin: il turno attraversa la mezzanotte
    unsigned daysMask = 0x7F;   // bit 0 = lunedi', riferito al giorno di inizio
    std::vector<ShiftBreak> breaks;
};

struct OperatorConfig {
    int id = 0;
    std::string name;
    std::string badge;
};

struct AlarmDefinition {
    int code = 0;
    std::string description;
    std::string category;
    AlarmSeverity severity = AlarmSeverity::Medium;
    bool causesStop = false;
    double weight = 1.0;
    double meanDurationSec = 300.0;
};

// ---- Dati acquisiti --------------------------------------------------------

struct ActiveAlarmSignal {
    int code = 0;
    int ackOperatorId = 0;  // 0 = non riconosciuto alla sorgente
};

struct MachineSample {
    int machineId = 0;
    bool online = false;
    MachineStatus status = MachineStatus::Offline;
    StopReason reason = StopReason::None;
    std::uint64_t totalCount = 0;  // contatori cumulativi
    std::uint64_t goodCount = 0;
    std::uint64_t scrapCount = 0;
    double speedPpm = 0.0;      // pezzi/minuto istantanei
    double lastCycleSec = 0.0;
    std::vector<ActiveAlarmSignal> alarms;
};

struct AcquisitionSnapshot {
    TimeMs ts = 0;
    bool connected = false;
    std::vector<MachineSample> samples;
};

// ---- Dati elaborati --------------------------------------------------------

// Grandezze additive da cui si ricava l'OEE a qualunque livello di aggregazione.
struct OeeSums {
    double plannedS = 0, operatingS = 0;
    double stoppedS = 0, alarmS = 0, maintenanceS = 0, offlineS = 0;
    double idealS = 0;  // tempo ciclo ideale * pezzi totali
    double total = 0, good = 0, scrap = 0;
    double plannedCount = 0;

    OeeSums& operator+=(const OeeSums& o) {
        plannedS += o.plannedS; operatingS += o.operatingS;
        stoppedS += o.stoppedS; alarmS += o.alarmS;
        maintenanceS += o.maintenanceS; offlineS += o.offlineS;
        idealS += o.idealS;
        total += o.total; good += o.good; scrap += o.scrap;
        plannedCount += o.plannedCount;
        return *this;
    }
};

struct ProductionRecord {
    int machineId = 0;
    int shiftId = 0;
    int shiftDate = 0;  // yyyymmdd del giorno di inizio turno
    TimeMs start = 0;
    TimeMs end = 0;
    OeeSums sums;
};

struct StateRecord {
    std::int64_t id = 0;
    int machineId = 0;
    MachineStatus status = MachineStatus::Offline;
    StopReason reason = StopReason::None;
    TimeMs start = 0;
    std::optional<TimeMs> end;
};

struct AlarmEvent {
    std::int64_t id = 0;
    int machineId = 0;
    int code = 0;
    std::string description;
    std::string category;
    AlarmSeverity severity = AlarmSeverity::Medium;
    bool causesStop = false;
    int shiftId = 0;
    TimeMs start = 0;
    std::optional<TimeMs> ack;
    std::optional<TimeMs> end;
    int operatorId = 0;
    std::int64_t causeId = 0;  // allarme che ha aperto la catena; 0 = e' questo la causa
    int sequence = 1;          // ordine di arrivo nella catena

    bool isCause() const { return causeId == 0; }
    AlarmState state() const {
        if (end) return AlarmState::Resolved;
        return ack ? AlarmState::Acknowledged : AlarmState::Unacknowledged;
    }
};

struct ShiftInstance {
    int shiftId = 0;  // 0 = periodo non pianificato
    int date = 0;
    TimeMs start = 0;
    TimeMs end = 0;
    bool contains(TimeMs t) const { return t >= start && t < end; }
};

struct OeeValue {
    std::optional<double> availability, performance, quality, oee;
};

struct MachineLive {
    int machineId = 0;
    MachineStatus status = MachineStatus::Offline;
    StopReason reason = StopReason::None;
    TimeMs statusSince = 0;
    OeeSums shift;
    OeeValue oee;
    double speedPpm = 0.0;
    double averageCycleSec = 0.0;
    int activeAlarms = 0;
    int unacknowledgedAlarms = 0;
    std::optional<AlarmSeverity> worstSeverity;
};

// Fotografia immutabile dello stabilimento, condivisa con la GUI per puntatore.
struct PlantSnapshot {
    TimeMs ts = 0;
    RunMode mode = RunMode::Simulation;
    bool connected = false;
    std::string source;
    ShiftInstance shift;
    std::vector<MachineLive> machines;
    std::array<int, kStatusCount> statusCounts{};
    OeeSums plantShift;
    std::vector<AlarmEvent> activeAlarms;
};
using PlantSnapshotPtr = std::shared_ptr<const PlantSnapshot>;

}  // namespace im
