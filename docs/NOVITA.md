# Novità

## 1.2.0 (22 dicembre 2026)

- **Causa degli allarmi**: per ogni macchina il primo allarme di un fermo è la causa ed è l'unico contato nelle statistiche. I successivi restano nel registro e nel report in ordine di arrivo. [Regole](CALCOLI.md#causa-e-conseguenze)
- **Dashboard personalizzabile**: ogni utente sceglie, sposta e ridimensiona i propri widget. [Istruzioni](GUIDA_UTENTE.md#personalizzare-la-dashboard)

Aggiornando dalla 1.1:

- Server e client vanno aggiornati insieme: con versioni diverse l'accesso viene rifiutato.
- I database vengono adattati al primo avvio e non si possono più aprire con la versione precedente. Per poter tornare indietro, copiare prima la cartella `data`.
- Gli allarmi già registrati restano tutti cause: MTTR, MTBF e conteggi dei periodi precedenti non cambiano.

## 1.1.0 (22 dicembre 2026)

- **Installatore per Windows** per il programma e per il server, che diventa un servizio di Windows. [Installazione](GUIDA_UTENTE.md#installazione)
- Con il programma installato i dati stanno in `C:\ProgramData\IndustrialMonitor`.

## 1.0.0 (22 dicembre 2026)

- OEE, macchine, linee, allarmi, registro eventi, report in PDF e CSV, simulatore.
- Lettura dei PLC via Modbus TCP, OPC UA, EtherNet/IP, Schneider e Siemens S7, con mappatura delle variabili dal programma.
- Server e client, utenti con tre ruoli, uso senza server.
- Pagina Stabilimento per gli amministratori e `aggiorna.bat` per aggiornare da GitHub.
