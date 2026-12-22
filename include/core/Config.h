#pragma once
#include <string>
#include <vector>

#include "core/Csv.h"
#include "core/Types.h"

namespace im {

struct ScenarioConfig {
    std::string id;
    std::string name;
    double speed = 1.0, alarms = 1.0, stops = 1.0, scrap = 1.0;
    int lineId = 0;  // 0 = tutte le linee
};

struct SimulationSettings {
    std::uint64_t seed = 1;
    std::string scenario = "normal";
    int updateIntervalMs = 1000;
    int historyDays = 30;
    int machineCount = 10;
    double speedMultiplier = 1.0;
    double cycleTimeMultiplier = 1.0;
    double alarmRateMultiplier = 1.0;
    double stopDurationMultiplier = 1.0;
    double scrapRateMultiplier = 1.0;
};

// Connessione ai server OPC UA, comune a tutte le macchine.
struct OpcUaSettings {
    std::string securityMode = "None";  // None, Sign, SignAndEncrypt
    std::string securityPolicy = "Basic256Sha256";
    std::string username;               // vuoto = accesso anonimo
    std::string passwordVariable = "IM_OPCUA_PASSWORD";  // variabile d'ambiente: la password non sta nei file
    std::string pkiPath = "pki";        // certificati, relativo alla cartella dei dati
};

// Collegamento fra client e server di Industrial Monitor.
struct NetworkSettings {
    bool client = false;                   // falso = postazione autonoma
    std::string server = "127.0.0.1";      // client: nome o indirizzo del server
    int port = 47800;
    std::string bindAddress = "0.0.0.0";   // server: interfaccia di ascolto
    int maxClients = 32;                   // server
    int offlineDays = 30;                  // client: validita' delle chiavi locali senza server
};

struct AppConfig {
    std::string directory;  // cartella di origine, UTF-8

    std::string plantName, plantCode, company;
    RunMode mode = RunMode::Simulation;
    std::string dataPath = "data", logPath = "logs", exportPath = "exports";

    int pollIntervalMs = 1000;
    int maxSampleGapSec = 15;
    int reconnectMinMs = 1000, reconnectMaxMs = 30000;
    int liveIntervalSec = 60, historyIntervalSec = 300;
    int commitIntervalMs = 500;
    int retentionDays = 400;

    double thresholdGood = 0.85, thresholdWarning = 0.65;
    std::string theme = "dark";
    std::string defaultRange = "last8h";
    int refreshSec = 5;
    CsvOptions csv;

    std::string logLevel = "info";
    int logMaxFileSizeMb = 5, logMaxFiles = 5;

    std::string liveProtocol = "modbus_tcp";
    int liveTimeoutMs = 1500;
    OpcUaSettings opcua;

    NetworkSettings network;

    SimulationSettings simulation;
    std::vector<ScenarioConfig> scenarios;
    std::vector<ShiftConfig> shifts;
    std::vector<OperatorConfig> operators;
    std::vector<LineConfig> lines;
    std::vector<MachineConfig> machines;
    std::vector<AlarmDefinition> alarms;

    const MachineConfig* machine(int id) const;
    const LineConfig* line(int id) const;
    const ShiftConfig* shift(int id) const;
    const OperatorConfig* operatorById(int id) const;
    const std::string& protocolOf(const MachineConfig& m) const { return m.protocol.empty() ? liveProtocol : m.protocol; }
    std::string liveSourceName() const;      // "OPC UA", "Modbus TCP + Siemens S7"...
    std::string machineLabel(int id) const;  // "M01 Pressa 250T"

    // Macchine usate dal simulatore: applica machineCount, generando
    // configurazioni aggiuntive se il numero richiesto supera quelle definite.
    std::vector<MachineConfig> simulatedMachines() const;
};

// Una macchina come la modifica l'amministratore. Le variabili dei PLC restano fuori:
// si gestiscono con PlcMapping, qui si sa solo se ci sono.
struct MachineSetup {
    MachineConfig config;  // protocol e' sempre indicato
    unsigned mapped = 0;   // bit i = variabili collegate per kPlcProtocols[i]
};

// Tutto cio' che l'amministratore modifica dalla pagina Stabilimento. Id 0 = elemento nuovo.
struct PlantSetup {
    std::int64_t revision = 0;  // evita di sovrascrivere le modifiche fatte da un altro PC
    std::string plantName, plantCode, company;
    int pollIntervalMs = 0, liveTimeoutMs = 0, retentionDays = 0;
    std::string securityMode, securityPolicy, username;  // OPC UA
    std::vector<LineConfig> lines;
    std::vector<MachineSetup> machines;
    std::vector<ShiftConfig> shifts;
    std::vector<OperatorConfig> operators;
    std::vector<AlarmDefinition> alarms;
};
PlantSetup setupOf(const AppConfig& config);
// Controlla tutto, scrive i file cambiati e restituisce la configurazione aggiornata.
// Se lancia, ne' i file ne' `current` sono cambiati. Gli id eliminati non vengono riusati:
// lo storico di una macchina tolta non passa a una nuova.
AppConfig saveSetup(const AppConfig& current, const PlantSetup& setup);

// Carica e valida tutti i file della cartella; lancia std::runtime_error con un
// messaggio che indica il file e il campo non valido.
AppConfig loadConfig(const std::string& directory);

// Lancia std::runtime_error se un parametro e' fuori intervallo.
void validateSimulation(const SimulationSettings& settings);

// Salva in application.json i soli parametri modificabili dall'interfaccia,
// preservando il resto del file.
void saveUserSettings(const AppConfig& config);
// Scrive in machines.json protocollo e variabili di una macchina, preservando il resto.
void savePlcMapping(const std::string& directory, int machineId, const PlcMapping& mapping);
// Salva modalita' e indirizzo del server; valgono dal riavvio. Lancia se i valori non sono validi.
void saveNetworkSettings(const std::string& directory, const NetworkSettings& network);

}  // namespace im
