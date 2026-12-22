# Comunicazione e dati reali

## Passare a LIVE

1. In `config/machines.json` impostare per ogni macchina `modbus.host`, `port`, `unitId` e `baseRegister`.
2. In Impostazioni scegliere LIVE, oppure scrivere `"mode": "LIVE"` in `config/application.json`.

Le macchine non raggiungibili appaiono OFFLINE e vengono ritentate con attesa crescente. Più macchine possono condividere lo stesso gateway.

## Mappa registri

14 holding register consecutivi per macchina (funzione 03), a partire da `baseRegister`. I valori a 32 bit hanno la parola alta per prima.

| Offset | Contenuto | Unità |
|---|---|---|
| +0 | Stato: 0 RUNNING, 1 STOPPED, 2 ALARM, 3 WARNING, 4 MAINTENANCE, 5 OFFLINE | |
| +1 | Causa del fermo (`StopReason` in `include/core/Types.h`) | |
| +2, +3 | Pezzi totali | contatore 32 bit |
| +4, +5 | Pezzi buoni | contatore 32 bit |
| +6, +7 | Pezzi scartati | contatore 32 bit |
| +8 | Velocità | pezzi/min x 10 |
| +9 | Ultimo ciclo | secondi x 100 |
| +10 ... +13 | Codici degli allarmi attivi, 0 = nessuno | |

I contatori sono cumulativi e possono azzerarsi: contano le differenze. I codici non presenti in `alarms.json` vengono comunque registrati.

## Aggiungere una sorgente

Implementare `IDataProvider` (`connect`, `disconnect`, `read`) e restituirla in `Application::createProvider`, oppure passare una `LiveProviderFactory` al costruttore di `Application`. Per OPC UA la libreria indicata è open62541. Database, calcoli e interfaccia non cambiano.
