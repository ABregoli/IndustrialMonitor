#pragma once
#include <string>

#include "core/Types.h"

namespace im {

// Contratto fra l'applicazione e qualunque sorgente dati (simulatore, PLC, gateway).
// I metodi sono chiamati dal solo thread di acquisizione e possono bloccare.
class IDataProvider {
public:
    virtual ~IDataProvider() = default;
    virtual RunMode mode() const = 0;
    virtual std::string name() const = 0;
    // Lancia std::runtime_error se la connessione non riesce.
    virtual void connect() = 0;
    virtual void disconnect() = 0;
    // Legge lo stato corrente di tutte le macchine. Una singola macchina non
    // raggiungibile va restituita con online = false; un'eccezione indica la
    // perdita dell'intera sorgente e avvia la riconnessione.
    virtual AcquisitionSnapshot read() = 0;
};

}  // namespace im
