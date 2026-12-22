#pragma once
#include <filesystem>
#include <string>

namespace im {

std::filesystem::path executableDirectory();

// Cartella di configurazione, database e log: quella indicata oppure, se vuota, accanto
// all'eseguibile o in %LOCALAPPDATA% se li' non si puo' scrivere (es. Programmi).
// Al primo avvio vi copia la configurazione di fabbrica.
std::filesystem::path prepareDataDirectory(const std::string& requestedUtf8);

}  // namespace im
