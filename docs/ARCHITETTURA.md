# Architettura

## 1. Architettura definitiva

Applicazione a strati con flusso dati a senso unico. La GUI non legge mai il database né la sorgente dati: riceve istantanee immutabili e risultati di analisi già calcolati.

```mermaid
flowchart LR
  SRC[Simulatore o PLC] -->|IDataProvider| ACQ[AcquisitionService<br/>thread acquisizione]
  ACQ -->|coda| PROC[DataProcessor<br/>thread elaborazione]
  PROC -->|coda| W[DatabaseWorker<br/>unico scrittore]
  W --> DB[(SQLite WAL)]
  DB --> ST[Analytics e report<br/>thread statistiche]
  PROC -->|PlantSnapshot| UI[GUI FLTK<br/>thread principale]
  ST -->|AnalyticsResult| UI
  UI -->|filtri, comandi| APP[Application]
```

| Thread | Compito |
|---|---|
| principale | sola interfaccia FLTK |
| acquisizione | lettura della sorgente (o passo del simulatore), riconnessione con attesa crescente |
| elaborazione | transizioni di stato, contatori, allarmi, istantanea dello stabilimento |
| database | scritture in transazione, unica connessione in scrittura |
| statistics | analisi, pagine del registro, report, con connessione in sola lettura |
| lifecycle | avvio, arresto e cambio modalità, serializzati |
| log | scrittura asincrona dei log (spdlog) |

Regole:

- I thread di lavoro raggiungono la GUI solo tramite `IUiDispatcher` (`Fl::awake`).
- Le istantanee superate vengono sostituite: se la GUI è lenta non si accumula arretrato.
- SIMULATION e LIVE usano file separati (`simulation.db`, `live.db`): i dati finti non si mescolano mai a quelli veri.
- Lo storico iniziale è prodotto dallo stesso simulatore e dallo stesso `DataProcessor` usati in tempo reale.

### Server e client

La GUI conosce solo `PlantService`, `UserService` e `DashboardStore`. In locale li realizzano `Application`, `LocalUsers` e `LocalDashboards`; con il server li realizza tutti `RemotePlant`, e `LocalDashboards` ne conserva la copia per quando il server manca. Il server è la stessa `Application` senza GUI, pubblicata da `PlantServer`.

```mermaid
flowchart LR
  GUI[GUI] --> PS{{PlantService}}
  PS --> APP[Application locale]
  PS --> RP[RemotePlant] -->|TLS, porta 47800| SRV[PlantServer] --> APP2[Application sul server]
  LOGIN[SignIn] --> SRV
  LOGIN -->|server assente| KEY[(client.db)]
```

Un thread per client sul server, uno di rete sul client. Il protocollo è a richiesta e risposta: il client chiede lo stato una volta al secondo. `network/Wire.h` elenca i campi scambiati una sola volta, per lettura e scrittura; a ogni loro modifica aumenta `kProtocolVersion` e client e server di versioni diverse si rifiutano.

## 2. Moduli e dipendenze

Ogni modulo è una libreria statica (`im::<nome>`), quindi una dipendenza non dichiarata non si collega.

```mermaid
flowchart TD
  main --> dashboard
  dashboard --> network & ui
  server --> network
  network --> app & auth
  auth --> database
  ui --> charts
  charts --> core
  app --> machines & production & alarms & database & communication & simulator & analytics & export
  export --> analytics
  analytics --> oee & alarms & database
  production --> oee
  simulator --> communication
  machines & oee & alarms & database & communication --> core
  core --> logging
```

| Modulo | Responsabilità |
|---|---|
| `core` | tipi, tempo, configurazione, code, `Application` (composizione dei servizi) |
| `oee` | formula OEE, perdite, calendario turni |
| `machines`, `production`, `alarms` | transizioni di stato, conteggi, ciclo di vita degli allarmi, catene di causa e conseguenze (`AlarmManager`), statistiche sulle sole cause (`AlarmStatistics`) |
| `database` | SQLite, migrazioni, query, scrittore |
| `communication` | `IDataProvider`, servizio di acquisizione, Modbus TCP, OPC UA, EtherNet/IP, Schneider, Siemens S7, esplorazione delle variabili per la mappatura (`PlcExplorer`), unione di più sorgenti (`CompositeDataProvider`) |
| `auth` | utenti, ruoli, chiavi derivate, blocco dopo errori ripetuti |
| `network` | canale TLS, protocollo, `PlantServer`, `RemotePlant`, scelta fra server e chiave locale (`SignIn`) |
| `simulator` | modello stocastico riproducibile |
| `analytics` | aggregazioni per periodo e filtro, priorità di intervento |
| `export` | PDF e CSV |
| `charts` | `ChartEngine`, `BaseChart`, `LineChart`, `BarChart`, `PieChart`, `HeatmapChart`, `TimelineChart`, `Interaction` (ChartInteraction), `DataModel` (ChartDataModel), `FilterManager` (ChartFilterManager), `chart_export` (ChartExport) |
| `ui` | tema, componenti (`CustomButton`, `CustomCard`, `CustomTable`, `CustomChart`, `CustomGauge`, `CustomSidebar`, `CustomHeader`, `StatusIndicator`, `AlarmIndicator`), barra filtri |
| `dashboard` | schermate e finestra principale; `DashboardLayout` descrive i widget disponibili e la disposizione scelta dall'utente |

`charts` non conosce macchine o allarmi: `Presenter` traduce i risultati in serie.

### Database

Tabelle: `ProductionLines`, `Machines`, `Shifts`, `Operators`, `ProductionTargets`, `ProductionRecords`, `OEERecords`, `MachineStates`, `AlarmEvents`. Le migrazioni in `database/migrations` sono incorporate nell'eseguibile e applicate in transazione. In `AlarmEvents` le colonne `cause_id` e `sequence` legano ogni conseguenza alla sua causa. `OEERecords` è l'aggregato orario usato per i periodi oltre 3 giorni.

Gli utenti sono in un database a parte (`users.db`, o `client.db` sui client), con le chiavi derivate dalle password e, nella colonna `dashboard`, la disposizione dei widget.

## 3. Librerie

| Libreria | Versione | Motivo |
|---|---|---|
| FLTK | 1.4.5 | richiesta; leggera, statica, supporta gli schermi ad alta densità |
| SQLite | 3.55.0 | nessun server, WAL per letture e scritture concorrenti |
| nlohmann/json | 3.12.0 | configurazione leggibile, errori con posizione |
| spdlog | 1.17.0 | log asincrono con rotazione |
| open62541 | 1.5.11 | OPC UA, indicata nella specifica; collegata staticamente. Per compilarla serve Python 3 |
| libplctag | 2.7.3 | EtherNet/IP; licenza MPL 2.0 o LGPL 2, usata senza modifiche e collegata staticamente |
| snap7 | 1.4.3 | Siemens S7; licenza LGPL 3.0, senza modifiche al codice, in una DLL separata (`snap7.dll`) sostituibile da chi riceve il programma |
| mbedTLS | 3.6.8 | firma e cifratura per open62541 e TLS fra client e server; versione a supporto esteso |
| GoogleTest | 1.18.0 | test; integrato con CTest |

**Grafici: widget FLTK propri invece di ImPlot.** ImPlot richiede Dear ImGui, un contesto OpenGL e un ciclo di ridisegno continuo dentro FLTK: due sistemi di input e di font, consumo costante e rischio sulle macchine con driver limitati. I widget propri ridisegnano solo quando serve.

**PDF: scrittore interno.** Tabelle e barre vettoriali non giustificano una dipendenza aggiuntiva.

**Modbus: client interno** basato su WinSock, limitato alla lettura di holding register e coil.

**OPC UA: letture periodiche, non sottoscrizioni.** Il servizio di acquisizione interroga già le sorgenti a cadenza fissa: le letture usano lo stesso percorso di Modbus. Le intestazioni di open62541 sono incluse solo in `OpcUaClient.cpp`.

**Una sola mappatura per tutti i protocolli con variabili.** `PlcClient` è l'interfaccia comune (lettura per nome, elenco delle variabili), con `OpcUaClient`, `EtherNetIpClient`, `SchneiderClient` e `SiemensClient`. Gli ultimi due derivano da `MemoryClient`, che raggruppa gli indirizzi vicini in poche richieste. `PlcDataProvider` traduce i valori nei dati della macchina; il protocollo si ricava dall'indirizzo e l'elenco è uno solo, `kPlcProtocols` in `Types.h`.

## 4. Struttura CMake

- `CMakeLists.txt`: opzioni, eseguibile, copia dei file di esecuzione, CPack.
- `cmake/Dependencies.cmake`: FetchContent con versioni fissate.
- `cmake/Modules.cmake`: una libreria per modulo, con dipendenze pubbliche e private.
- `cmake/EmbedMigrations.cmake`: incorpora le migrazioni SQL.
- `cmake/CopyRuntimeFiles.cmake`: copia configurazione e temi accanto all'eseguibile senza sovrascrivere le modifiche dell'utente.
- `cmake/BuildInstaller.cmake` e `installer/`: installatore NSIS 3.13 (licenza zlib, scaricato solo per questo passo).
- `CMakePresets.json`: preset `vs2022`, con build e test `debug` e `release`.

## 5. Piano di implementazione

Le fasi e l'ordine effettivamente seguito sono in [FASI.md](FASI.md).

## 6. Rischi tecnici

| Rischio | Contromisura |
|---|---|
| Blocco della GUI | nessuna lettura di database o rete nel thread principale |
| Perdita di dati all'arresto | la coda viene svuotata prima di chiudere; WAL e transazioni |
| Sorgente instabile | riconnessione con attesa crescente; macchine OFFLINE; i vuoti non contano come tempo di marcia |
| Contatori PLC azzerati o incoerenti | si usano le differenze; i salti non plausibili vengono scartati e registrati nel log |
| Volumi crescenti | aggregato orario, indici, riduzione dei punti disegnati, conservazione configurabile |
| Cambio dell'ora legale | istanti salvati in UTC, turni calcolati in ora locale |
| Cambio di PLC o protocollo | tutto passa da `IDataProvider` |

### Limiti noti

- I client Modbus, OPC UA, EtherNet/IP, Schneider e Siemens sono stati provati contro server di test locali, non contro PLC fisici.
- Le impostazioni di sicurezza OPC UA sono comuni a tutti i server.
- Il riconoscimento degli allarmi è registrato nell'applicazione e non viene scritto nel PLC.
- All'arresto gli allarmi e gli stati aperti vengono chiusi: il tempo a programma spento è "dato mancante", non fermo.
- I dati registrati da un client durante l'assenza del server restano su quel PC.
- L'installatore e gli eseguibili non hanno una firma digitale.
