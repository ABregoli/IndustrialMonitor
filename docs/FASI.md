# Fasi di sviluppo e verifiche

Le prime undici fasi sono quelle del piano iniziale, le altre sono state aggiunte su richiesta. Ordine seguito nelle prime: prima il nucleo senza interfaccia (fasi 1, 3, 4, 6, 7 e i motori di 8, 9, 10), poi componenti e grafici (2, 5), infine le schermate. In questo modo ogni schermata è nata su dati già verificati dai test.

| Fase | Realizzato | Verifica |
|---|---|---|
| 1. Struttura | CMake, moduli, configurazione JSON, log, codici di errore con nome del file | compilazione senza avvisi con `/W4`; test di configurazione, code, tempo e CSV |
| 2. GUI | finestra, tema, sidebar, intestazione, barra filtri, componenti | avvio reale, clic reali su tutte le voci, schermate a 1280x720, 1920x1080, 3840x2160 |
| 3. Dashboard e OEE | KPI, formula OEE, perdite, turni | test su formula, casi limite, pause, turno notturno, cambio turno |
| 4. Simulatore | modello riproducibile, 6 scenari, da 1 a 200 macchine | test di riproducibilità ed effetto degli scenari |
| 5. Grafici | 5 tipi di grafico, interazioni, selezione condivisa | test con eventi FLTK reali: zoom, scorrimento, rettangolo, intervallo, legenda, clic; 100.000 punti |
| 6. Allarmi | ciclo di vita, MTTR, MTBF, ricorrenze | test su ciclo di vita e statistiche |
| 7. SQLite | schema, migrazioni, scrittore, backup, conservazione | test di integrazione; analisi su 100.000 record sotto 500 ms |
| 8. Macchine | tabella e dettaglio | controllo visivo |
| 9. Linee | schede e confronti | test di coerenza dei filtri, controllo visivo |
| 10. Report | 5 report in PDF e CSV, PNG dei grafici | test sulla struttura dei PDF, apertura e controllo delle pagine |
| 11. Ottimizzazione | analisi fuori dal thread GUI, aggregato orario, riduzione dei punti | misure sotto |
| 12. OPC UA | client open62541, certificati, uso insieme a Modbus | 15 test contro un server OPC UA locale e sulla decodifica, 2 sulla configurazione: qualità dei dati, riconnessione, rinnovo del canale, cifratura, certificati, utente e password |
| 13. Server e client | server senza GUI, client, utenti con tre ruoli, chiavi locali | 26 test su chiavi, blocchi, ruoli, protocollo, certificato, caduta e ripresa del collegamento, uso senza server; prova reale dei due programmi sullo stesso PC |
| 14. Mappatura ed EtherNet/IP | pagina "Variabili PLC", client libplctag per i tag Logix, Micro800 e Omron | 12 test contro un PLC Logix simulato: strutture, vettori, bit, programmi, slot errato, elenco malformato, riconnessione, mappatura in locale e attraverso il server; prova reale del programma in LIVE con il PLC simulato |
| 15. Stabilimento | pagina dell'amministratore per macchine, linee, allarmi, turni, operatori e dati generali | 6 test: salvataggio, id mai riusati, dati errati e scrittura interrotta senza file modificati, uso immediato, ruoli attraverso il server, numeri scritti a mano; prova reale del programma |
| 16. Schneider e Siemens | indirizzi %MW e %M via Modbus TCP, blocchi dati S7 con snap7 | 9 test contro PLC simulati: indirizzi, tipi, richieste raggruppate, indirizzi inesistenti, elenco, riconnessione, LIVE con le due marche insieme; prova reale del programma con i server di pymodbus e python-snap7 |
| 17. Installatore | setup NSIS per programma e server, server come servizio di Windows, dati in ProgramData | 1 test sulla cartella dei dati; installazione, aggiornamento, rifiuto con programma aperto o cartella occupata e rimozione provati con una variante senza privilegi |
| 18. Causa degli allarmi | catene per macchina, statistiche sulle sole cause, registro e report in ordine di arrivo | 7 test: catene, preavvisi, macchine separate, statistiche, ordinamento, database di versioni precedenti |
| 19. Dashboard personalizzabile | 29 widget da aggiungere, spostare e ridimensionare, disposizione per utente locale e sul server | 10 test; programma vero: aggiunta, trascinamento, salvataggio, uscita e nuovo accesso |

Totale: 177 test automatici, superati in Debug e Release.

## Misure

PC di sviluppo, Release, 10 macchine, 30 giorni di storico. Valori della versione 1.0:

| Misura | Valore |
|---|---|
| Primo avvio con generazione dello storico | circa 1,5 s |
| Analisi delle 24 ore | 20-35 ms |
| CPU a regime, finestra aperta | circa 1,5% di un core (media su 15 s) |
| Memoria | circa 40 MB |
| Risorse GDI prima e dopo 40 cambi pagina | 56 e 60 |

## Non verificato

- Installatore con privilegi di amministratore: servizio, permessi delle cartelle e regola del firewall non ancora provati.
- Funzionamento continuo per giorni: provate solo sessioni brevi.
- PLC fisici: Modbus, OPC UA, EtherNet/IP, Schneider e Siemens provati contro server locali nei test. Il server OPC UA di prova usa la stessa libreria del client, quindi la compatibilità con altri produttori resta da verificare.
- Server e client su PC diversi: provati solo sullo stesso PC, attraverso la rete locale interna.
- Monitor 4K fisico: provata la disposizione a 3840x2160 fuori schermo.
