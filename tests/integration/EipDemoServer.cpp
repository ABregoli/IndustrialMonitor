// PLC simulato con una pressa in produzione. Si ferma con Ctrl+C.
#include "EipTestServer.h"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    using S = im::test::EipServer;
    try {
        S plc({.port = static_cast<std::uint16_t>(argc > 1 ? std::atoi(argv[1]) : 44818)});
        plc.addUdt(1, "Pressa_T", {{"Stato", S::Dint}, {"PezziTotali", S::Dint}, {"PezziBuoni", S::Dint}, {"PezziScarti", S::Dint}, {"Velocita", S::Real}, {"TempoCiclo", S::Real},
                                   {"RiparoAperto", S::Bool}, {"CodiciAllarme", S::Dint, 4}});
        plc.addTag("Pressa", 0, 1);
        plc.addTag("Ingressi", S::Dword, 0, {1});
        plc.addTag("Program:Forno.Temperatura", S::Real);
        plc.addTag("Program:Forno.Stato", S::Int);
        std::printf("PLC simulato su %s\n", plc.url().c_str());
        std::fflush(stdout);
        for (int n = 0;; ++n) {
            plc.set("Pressa.Stato", 1);
            plc.set("Pressa.PezziTotali", 1200 + n);
            plc.set("Pressa.PezziBuoni", 1180 + n - n / 50);
            plc.set("Pressa.PezziScarti", 20 + n / 50);
            plc.set("Pressa.Velocita", 60.0 + n % 5 * 0.5);
            plc.set("Pressa.TempoCiclo", 1.0);
            plc.set("Program:Forno.Temperatura", 180 + n % 7 * 0.3);
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
