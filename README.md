# Industrial Monitor

Applicazione desktop per Windows 10/11 che monitora la produzione di uno stabilimento: OEE, stato delle macchine, allarmi e report. Scritta in C++20 con interfaccia FLTK, database SQLite e grafici interattivi nativi. Versione attuale: 1.2.0 ([novità](docs/NOVITA.md)).

![Dashboard](docs/images/dashboard.png)

## Avvio rapido

Servono Visual Studio 2022 (carico di lavoro "Sviluppo di applicazioni desktop con C++"), CMake 3.25 o successivo, Git e Python 3 (usato solo durante la compilazione, per la libreria OPC UA). Le librerie vengono scaricate da CMake alla prima configurazione.

```powershell
git clone https://github.com/ABregoli/IndustrialMonitor.git
cd IndustrialMonitor
cmake --preset vs2022
cmake --build --preset release
ctest --preset release
.\build\vs2022\Release\IndustrialMonitor.exe
```

In alternativa: in Visual Studio aprire `build\vs2022\IndustrialMonitor.sln` dopo la configurazione, `IndustrialMonitor` è già il progetto di avvio.

Al primo avvio si crea l'amministratore (nome utente e password a scelta), poi il programma parte in modalità SIMULATION con 10 macchine su 3 linee e genera 30 giorni di storico (un paio di secondi).

Per aggiornare in seguito basta un doppio clic su `aggiorna.bat`: scarica l'ultima versione del `main` da GitHub e ricompila programma e server. Vanno chiusi prima; configurazione, database e utenti restano com'erano. Vale per questa cartella: i PC con il programma installato si aggiornano eseguendo un nuovo installatore. Con un server, aggiornare insieme server e client.

Per creare l'installatore per gli altri PC, che non richiedono Visual Studio né altro:

```powershell
cmake --build --preset release --target installer
```

Il file è `dist\IndustrialMonitor-VERSIONE-setup.exe`: vedere [Installazione](docs/GUIDA_UTENTE.md#installazione). In alternativa, uno ZIP da copiare:

```powershell
cpack --config build\vs2022\CPackConfig.cmake -C Release -B dist
```

## Funzioni

| Schermata | Contenuto |
|---|---|
| Dashboard | KPI con target e confronti, stato dello stabilimento, schede macchina, andamenti, priorità di intervento. Ogni utente sceglie e dispone i propri widget |
| Macchine | Tabella del turno, confronti e dettaglio della singola macchina con timeline di fermi e allarmi |
| Linee | OEE aggregato, produzione, fermi e scarti per linea |
| Analisi OEE | Valori attuale, turno, giorno, settimana, mese; storico; confronti per macchina, linea e turno |
| Allarmi | MTTR, MTBF, top 10, gravità, categorie, heatmap, timeline, allarmi ricorrenti. Per ogni fermo conta solo il primo allarme, la causa |
| Registro eventi | Causa e conseguenze di ogni fermo in ordine di arrivo; ricerca, filtri, ordinamento, riconoscimento a nome dell'utente |
| Report | OEE per turno e giornaliero, allarmi, fermi, comparativo, in PDF e CSV |
| Variabili PLC | Collegamento delle variabili OPC UA, EtherNet/IP, Schneider e Siemens ai dati di ogni macchina, con i valori in diretta |
| Impostazioni | Modalità SIMULATION o LIVE, parametri del simulatore, soglie, backup, collegamento al server |
| Stabilimento | Solo amministratori: macchine, linee, allarmi, turni, operatori, lettura dei PLC e conservazione dei dati |
| Utenti | Amministratori, manutentori e operatori macchina; cambio della propria password |

| Allarmi | Dettaglio macchina |
|---|---|
| ![Allarmi](docs/images/allarmi.png) | ![Dettaglio macchina](docs/images/macchina_dettaglio.png) |

| Registro eventi | Dashboard personalizzata |
|---|---|
| ![Registro eventi](docs/images/registro.png) | ![Personalizza la Dashboard](docs/images/dashboard_personalizza.png) |

| Linee | Analisi OEE |
|---|---|
| ![Linee](docs/images/linee.png) | ![Analisi OEE](docs/images/oee.png) |

Tutti i grafici hanno zoom con rotella o rettangolo, scorrimento, tooltip, legenda cliccabile, esportazione PNG e CSV. Un clic su una macchina o un intervallo selezionato su un grafico filtrano tutta l'applicazione.

## Dati reali

La modalità LIVE legge i PLC via **Modbus TCP** (anche con indirizzi Schneider), **OPC UA**, **EtherNet/IP** e **Siemens S7**, anche insieme nello stesso stabilimento. Le variabili si collegano dalla pagina "Variabili PLC", senza scrivere file. Mappa registri, nodi e certificati sono in [Comunicazione e PLC](docs/COMUNICAZIONE.md). I protocolli sono stati provati contro server di test, non ancora contro PLC fisici. Altre sorgenti si aggiungono implementando `IDataProvider`.

![Variabili PLC](docs/images/variabili.png)

## Server e client

Il programma funziona da solo su un PC, oppure come client di `IndustrialMonitorServer.exe`, che legge i PLC, conserva i dati e verifica gli utenti per tutti. Se il server non risponde, chi è già entrato da quel PC accede con la chiave conservata nel database locale. Installazione, ruoli e sicurezza: [Server, client e utenti](docs/SERVER_CLIENT.md).

| Accesso | Utenti |
|---|---|
| ![Accesso](docs/images/accesso.png) | ![Utenti](docs/images/utenti.png) |

## Documentazione

- [Architettura](docs/ARCHITETTURA.md): moduli, dipendenze, librerie, CMake, piano, rischi
- [Novità](docs/NOVITA.md) di ogni versione
- [Guida all'uso](docs/GUIDA_UTENTE.md): Dashboard, allarmi, impostazioni, report, installazione
- [Server, client e utenti](docs/SERVER_CLIENT.md)
- [Comunicazione e PLC](docs/COMUNICAZIONE.md)
- [Calcoli](docs/CALCOLI.md): OEE, causa degli allarmi, MTTR, MTBF, casi limite
- [Fasi di sviluppo e verifiche](docs/FASI.md)
