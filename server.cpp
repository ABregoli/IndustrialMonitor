// Industrial Monitor Server: acquisizione, database e utenti senza interfaccia grafica.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <string>

#include "core/DataDirectory.h"
#include "core/Path.h"
#include "logging/Log.h"
#include "network/PlantServer.h"
#include "network/SignIn.h"

namespace {
using namespace im;

constexpr wchar_t kServiceName[] = L"IndustrialMonitorServer";
SERVICE_STATUS_HANDLE service = nullptr;  // nullo quando il server gira in una console
HANDLE stopEvent = nullptr;
std::atomic<bool> finished{false};

BOOL WINAPI onConsole(DWORD event) {
    SetEvent(stopEvent);
    // Alla chiusura della finestra o del sistema Windows termina il processo al ritorno: si attende il salvataggio dei dati.
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT)
        while (!finished) Sleep(50);
    return TRUE;
}

void reportService(DWORD state, DWORD error = 0) {
    if (!service) return;
    SERVICE_STATUS s{};
    s.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    s.dwCurrentState = state;
    s.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    s.dwWin32ExitCode = error;
    s.dwServiceSpecificExitCode = error ? 1 : 0;
    s.dwWaitHint = state == SERVICE_RUNNING || state == SERVICE_STOPPED ? 0 : 30000;
    SetServiceStatus(service, &s);
}

DWORD WINAPI onServiceControl(DWORD control, DWORD, void*, void*) {
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        reportService(SERVICE_STOP_PENDING);
        SetEvent(stopEvent);
        return NO_ERROR;
    }
    return control == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}

std::string toUtf8(const std::wstring& w) {
    std::string s(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr);
    return s;
}

// Dalla console in Unicode; con l'ingresso rediretto, una riga UTF-8.
std::string ask(const char* prompt, bool hidden = false) {
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    std::cout << prompt << std::flush;
    if (!GetConsoleMode(in, &mode)) {
        std::string line;
        if (!std::getline(std::cin, line)) throw std::runtime_error("dato mancante in ingresso");
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::cout << '\n';
        return line;
    }
    if (hidden) SetConsoleMode(in, mode & ~static_cast<DWORD>(ENABLE_ECHO_INPUT));
    wchar_t buffer[512];
    DWORD n = 0;
    const BOOL ok = ReadConsoleW(in, buffer, 512, &n, nullptr);
    if (hidden) { SetConsoleMode(in, mode); std::cout << '\n'; }
    if (!ok || n == 0) throw std::runtime_error("operazione annullata");
    std::wstring w(buffer, n);
    while (!w.empty() && (w.back() == L'\n' || w.back() == L'\r')) w.pop_back();
    return toUtf8(w);
}

// Crea un amministratore, o ne reimposta la password se il nome esiste gia'.
void setAdministrator(UserStore& users) {
    std::cout << "Amministratore del server\n";
    User u;
    u.username = ask("Nome utente: ");
    for (const auto& x : users.users()) if (_stricmp(x.username.c_str(), u.username.c_str()) == 0) u = x;
    if (u.id == 0) u.name = ask("Nome e cognome: ");
    const std::string password = ask("Password (almeno 8 caratteri): ", true);
    if (ask("Ripetere la password: ", true) != password) throw std::invalid_argument("Le password non coincidono");
    u.role = Role::Administrator;
    u.active = true;
    users.save(u, password);
    std::cout << "Amministratore salvato.\n";
}

int run(int argc, char** argv) {
    std::string data;
    bool admin = false, fingerprint = false;
    int port = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--data" && i + 1 < argc) data = argv[++i];
        else if (a == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--admin") admin = true;
        else if (a == "--fingerprint") fingerprint = true;
        else if (a == "--service") continue;
        else {
            std::cout << "Uso: IndustrialMonitorServer [--data CARTELLA] [--port PORTA] [--admin] [--fingerprint]\n"
                         "  --admin        crea un amministratore o ne reimposta la password, poi termina\n"
                         "  --fingerprint  mostra l'impronta del certificato, poi termina\n"
                         "  --service      usato da Windows quando il server e' installato come servizio\n";
            return a == "--help" ? 0 : 2;
        }
    }
    const auto base = prepareDataDirectory(data, "IndustrialMonitorServer");
    AppConfig config = loadConfig(pathToUtf8(base / "config"));
    const auto dataDir = base / pathFromUtf8(config.dataPath);
    std::filesystem::create_directories(dataDir);
    log::initialize({pathToUtf8(base / pathFromUtf8(config.logPath) / "server"), config.logLevel, static_cast<std::size_t>(config.logMaxFileSizeMb), static_cast<std::size_t>(config.logMaxFiles)});

    const auto identity = ServerIdentity::loadOrCreate(pathToUtf8(dataDir / "server.pem"));
    if (fingerprint) { std::cout << identity.fingerprint << '\n'; return 0; }
    UserStore users(pathToUtf8(dataDir / SignIn::storeName(false)));
    if (service && users.empty()) throw std::runtime_error("nessun utente: creare l'amministratore con --admin");
    if (admin || users.empty()) setAdministrator(users);
    if (admin) return 0;

    if (!service) SetConsoleCtrlHandler(onConsole, TRUE);
    PlantServer::Options options{config.network.bindAddress, port ? port : config.network.port, config.network.maxClients};
    InlineDispatcher dispatcher;
    Application app(std::move(config), pathToUtf8(base), dispatcher);
    PlantServer server(app, users, identity, options);
    app.start();
    std::cout << "Industrial Monitor Server in ascolto sulla porta " << server.port() << "\nImpronta da confrontare al primo accesso dei client:\n" << server.fingerprint()
              << "\nCtrl+C per terminare.\n" << std::flush;
    reportService(SERVICE_RUNNING);
    WaitForSingleObject(stopEvent, INFINITE);
    std::cout << "Arresto in corso...\n" << std::flush;
    server.stop();
    app.stop();
    return 0;
}
int guardedRun(int argc, char** argv) {
    int result = 1;
    try {
        result = run(argc, argv);
    } catch (const std::exception& e) {
        log::error("server", "errore fatale: {}", e.what());
        std::cerr << "Errore: " << e.what() << '\n';
    }
    log::shutdown();
    finished = true;
    return result;
}

void WINAPI serviceMain(DWORD, wchar_t**) {
    service = RegisterServiceCtrlHandlerExW(kServiceName, onServiceControl, nullptr);
    if (!service) return;
    reportService(SERVICE_START_PENDING);
    const int result = guardedRun(__argc, __argv);
    reportService(SERVICE_STOPPED, result == 0 ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR);
}
}  // namespace

int main(int argc, char** argv) {
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (std::any_of(argv + 1, argv + argc, [](const std::string& a) { return a == "--service"; })) {
        wchar_t name[] = L"IndustrialMonitorServer";
        const SERVICE_TABLE_ENTRYW table[] = {{name, serviceMain}, {nullptr, nullptr}};
        if (StartServiceCtrlDispatcherW(table)) return 0;
        std::cerr << "--service si usa solo dai Servizi di Windows.\n";
        return 2;
    }
    SetConsoleOutputCP(CP_UTF8);
    return guardedRun(argc, argv);
}
