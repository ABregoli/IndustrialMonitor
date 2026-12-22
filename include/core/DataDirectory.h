#pragma once
#include <filesystem>
#include <string>

namespace im {

// Presente accanto all'eseguibile solo se il programma e' stato installato con il setup.
inline constexpr const char* kInstalledMarker = "installato.txt";

std::filesystem::path executableDirectory();

// Cartella dei dati quando non ne viene indicata una: %PROGRAMDATA%\nome per il programma
// installato, comune a tutti gli utenti del PC; altrimenti accanto all'eseguibile, o in
// %LOCALAPPDATA% se li' non si puo' scrivere.
std::filesystem::path defaultDataDirectory(const std::filesystem::path& exe, const std::string& name);

// Cartella di configurazione, database e log: quella indicata oppure, se vuota, quella
// predefinita. Al primo avvio vi copia la configurazione di fabbrica.
std::filesystem::path prepareDataDirectory(const std::string& requestedUtf8, const std::string& name = "IndustrialMonitor");

}  // namespace im
