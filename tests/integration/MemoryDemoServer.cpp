// Due PLC simulati con una pressa in produzione, per provare a mano la pagina
// "Variabili PLC": memory_demo_server [porta Schneider] [porta Siemens]. Ctrl+C per fermare.
#include "MemoryTestServers.h"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    try {
        im::test::SchneiderServer schneider(static_cast<std::uint16_t>(argc > 1 ? std::atoi(argv[1]) : 502));
        im::test::SiemensServer siemens(static_cast<std::uint16_t>(argc > 2 ? std::atoi(argv[2]) : 102));
        siemens.addBlock(1, 64);
        siemens.addBlock(20, 400);
        siemens.start();
        std::printf("Schneider %s\n  %%MW0 stato, %%MW2:DINT totali, %%MW4:DINT buoni, %%MW6:REAL velocita', %%M5 riparo aperto\n", schneider.url().c_str());
        std::printf("Siemens %s\n  DB1.DBW0 stato, DB1.DBD2 totali, DB1.DBD6 buoni, DB1.DBD10:REAL velocita', DB1.DBX14.0 riparo aperto\n", siemens.url().c_str());
        std::fflush(stdout);
        for (std::uint32_t n = 0;; ++n) {
            const std::uint32_t total = 70'000 + n, good = total - 300 - n / 50;
            const float speed = 60.0f + static_cast<float>(n % 5) * 0.5f;
            schneider.word(0, 0);
            schneider.dword(2, total);
            schneider.dword(4, good);
            schneider.real(6, speed);
            siemens.set(1, 0, 0);
            siemens.set(1, 2, total, 4);
            siemens.set(1, 6, good, 4);
            siemens.real(1, 10, speed);
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
