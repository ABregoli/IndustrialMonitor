// PLC simulato con una pressa in produzione. Si ferma con Ctrl+C.
#include "OpcUaTestServer.h"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    try {
        im::test::OpcUaServer plc({}, static_cast<std::uint16_t>(argc > 1 ? std::atoi(argv[1]) : 4840));
        plc.addFolder("Pressa", {"Stato", "PezziTotali", "PezziBuoni", "PezziScarti", "Velocita", "TempoCiclo", "RiparoAperto", "CodiciAllarme"});
        plc.addFolder("Forno", {"Temperatura", "Stato"});
        plc.setCodes("Pressa.CodiciAllarme", {0, 0, 0, 0});
        std::printf("PLC simulato su %s\n", plc.url().c_str());
        std::fflush(stdout);
        for (UA_Int32 n = 0;; ++n) {
            plc.set<UA_Int32>("Pressa.Stato", 1, UA_TYPES_INT32);
            plc.set<UA_Int32>("Pressa.PezziTotali", 1200 + n, UA_TYPES_INT32);
            plc.set<UA_Int32>("Pressa.PezziBuoni", 1180 + n - n / 50, UA_TYPES_INT32);
            plc.set<UA_Int32>("Pressa.PezziScarti", 20 + n / 50, UA_TYPES_INT32);
            plc.set<UA_Double>("Pressa.Velocita", 60.0 + n % 5 * 0.5, UA_TYPES_DOUBLE);
            plc.set<UA_Double>("Pressa.TempoCiclo", 1.0, UA_TYPES_DOUBLE);
            plc.set<UA_Boolean>("Pressa.RiparoAperto", false, UA_TYPES_BOOLEAN);
            plc.set<UA_Double>("Forno.Temperatura", 180 + n % 7 * 0.3, UA_TYPES_DOUBLE);
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
