#pragma once
#include <functional>
#include <memory>
#include <string>

#include "analytics/Analytics.h"
#include "communication/PlcClient.h"
#include "core/Config.h"
#include "export/ReportGenerator.h"

namespace im {

// Variabili di una macchina, come scritte in machines.json.
struct MachineMapping {
    int machineId = 0;
    std::string label;
    std::string protocol;  // in uso: "modbus_tcp", "opc_ua" o "ethernet_ip"
    PlcMapping opcua, ethernetIp;
};

// Tutto cio' che l'interfaccia chiede allo stabilimento. Due realizzazioni:
// Application (acquisizione e database in questo processo) e RemotePlant (server).
// I metodi non bloccano; le callback arrivano nel thread GUI.
class PlantService {
public:
    virtual ~PlantService() = default;

    // Da impostare prima di start().
    std::function<void(PlantSnapshotPtr)> onSnapshot;
    std::function<void(const std::string& message, bool ready)> onStatus;
    std::function<void(const std::string& message, bool error)> onNotice;  // esito di un comando
    std::function<void(const std::string& reason)> onSessionEnded;         // solo server: serve un nuovo accesso

    virtual void start() = 0;
    virtual void stop() = 0;

    virtual std::shared_ptr<const AppConfig> config() const = 0;
    virtual bool ready() const = 0;

    virtual void setMode(RunMode mode) = 0;
    virtual void setSimulation(const SimulationSettings& settings) = 0;
    virtual void setThresholds(double good, double warning) = 0;
    // Con il server l'operatore e' sempre l'utente collegato.
    virtual void acknowledgeAlarm(std::int64_t id, int operatorId) = 0;

    virtual void requestAnalytics(const FilterState& filter, std::function<void(std::shared_ptr<const AnalyticsResult>)> done) = 0;
    virtual void requestAlarmPage(const AlarmQuery& query, std::function<void(AlarmPage)> done) = 0;
    using FileCallback = std::function<void(const std::string& path, const std::string& error)>;
    virtual void requestReport(ReportType type, const FilterState& filter, bool pdf, const std::string& path, FileCallback done) = 0;
    // Con il server la copia resta sul server, nella sua cartella di esportazione.
    virtual void backupDatabase(const std::string& path, FileCallback done) = 0;

    // --- Variabili dei PLC. Nella versione con server e' il server a collegarsi ai PLC.
    using MappingsCallback = std::function<void(std::vector<MachineMapping>, const std::string& error)>;
    using NodesCallback = std::function<void(std::vector<PlcClient::Node>, const std::string& error)>;
    using ValuesCallback = std::function<void(std::vector<PlcClient::Value>, const std::string& error)>;
    virtual void requestMappings(MappingsCallback done) = 0;
    virtual void browsePlc(const std::string& endpoint, const std::string& parent, NodesCallback done) = 0;
    virtual void readPlc(const std::string& endpoint, const std::vector<std::string>& nodes, ValuesCallback done) = 0;
    // Passa la macchina a OPC UA; in LIVE la lettura riparte subito con i nuovi nodi.
    virtual void saveMapping(int machineId, const PlcMapping& mapping, std::function<void(const std::string& error)> done) = 0;

    // --- Macchine, linee, turni e altri dati dello stabilimento (amministratori).
    virtual void requestSetup(std::function<void(PlantSetup, const std::string& error)> done) = 0;
    // Riavvia l'acquisizione con la nuova configurazione.
    virtual void saveSetup(const PlantSetup& setup, std::function<void(const std::string& error)> done) = 0;

    virtual std::string exportDirectory() const = 0;
    virtual std::string databasePath(RunMode mode) const = 0;
};

}  // namespace im
