#pragma once
#include <cstdint>
#include <string>

namespace im {

// Apre un collegamento TCP entro `timeoutMs` e restituisce il socket, bloccante e con
// lo stesso limite su invio e ricezione. Lancia std::runtime_error. `ipv4`, se indicato,
// limita la ricerca a IPv4 e riceve l'indirizzo numerico.
std::uintptr_t connectTcp(const std::string& host, std::uint16_t port, int timeoutMs, std::string* ipv4 = nullptr);
void closeTcp(std::uintptr_t socket);

}  // namespace im
