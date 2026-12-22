# Guida all'uso

## Accesso

Si entra con nome utente e password. Al primo avvio si crea l'amministratore, che aggiunge gli altri dalla pagina Utenti. "Esci", in basso a sinistra, torna all'accesso; su una postazione autonoma la registrazione dei dati continua. Ruoli e uso con il server: [Server, client e utenti](SERVER_CLIENT.md).

## Filtri

La barra in alto vale per tutte le schermate: stabilimento, linea, macchina, turno e periodo (1 h, 8 h, 24 h, 7 g, 30 g o date a scelta nel formato `gg/mm/aaaa hh:mm`). "Azzera filtri" torna alla situazione iniziale.

Un clic su una macchina in un grafico la seleziona ovunque; un secondo clic la deseleziona. Un clic su una scheda della Dashboard apre il dettaglio.

## Grafici

| Azione | Comando |
|---|---|
| Zoom | rotella verso l'alto sul punto di interesse |
| Zoom su un'area | Maiusc + trascinamento, tasto destro, oppure pulsante lente |
| Scorrere | trascinamento, dopo uno zoom |
| Filtrare tutto su un intervallo | Ctrl + trascinamento, oppure pulsante intervallo |
| Nascondere una serie | clic sulla legenda |
| Tornare alla vista completa | doppio clic |
| Esportare | pulsanti immagine (PNG) e tabella (CSV) |

A vista completa la rotella verso il basso scorre la pagina.

## Colori

Verde da 85%, giallo da 65%, rosso sotto. Le soglie si cambiano in Impostazioni. Lo stato è sempre indicato anche a parole.

## Riconoscere un allarme

Registro eventi: selezionare una riga "Non riconosciuto", premere Riconosci. L'allarme resta registrato a nome dell'utente collegato.

## Collegare le variabili di un PLC

Pagina "Variabili PLC": [istruzioni](COMUNICAZIONE.md#mappare-le-variabili-dal-programma).

## Modificare macchine e stabilimento

Pagina "Stabilimento", visibile solo agli amministratori. Le schede in alto scelgono che cosa modificare; a sinistra c'è l'elenco, a destra i dati dell'elemento scelto.

![Stabilimento](images/stabilimento.png)

- **Nuovo** prepara un elemento vuoto, **Duplica** una copia della macchina scelta. Niente cambia finché non si preme **Salva**.
- Salva riavvia la lettura delle macchine con i nuovi dati. Con il server la modifica vale per tutti i PC.
- I dati non validi vengono rifiutati e i file restano com'erano. Se un altro PC ha salvato nel frattempo, la pagina si aggiorna e chiede di ripetere la modifica.
- **Elimina** toglie la macchina da schermate e report e cancella il collegamento alle variabili del PLC. Il suo storico resta nel database, ma una macchina aggiunta in seguito non lo eredita.
- Una linea si elimina solo quando nessuna macchina la usa. I turni non possono sovrapporsi; le pause si scrivono come `10:00 15, 12:30 30` (ora e minuti).
- OPC UA, EtherNet/IP, Schneider e Siemens si possono scegliere dopo aver collegato le variabili della macchina dalla pagina "Variabili PLC".
- Generale: ridurre "Dati tenuti (giorni)" elimina subito e per sempre i dati più vecchi.

Restano nei file di `config`: percorsi, log, tema, scenari del simulatore.

## Report

Usano i filtri attivi e finiscono nella cartella `exports`. Da riga di comando:

```powershell
.\IndustrialMonitor.exe --reports C:\Report
```

crea tutti i report delle ultime 24 ore e termina. Su una postazione autonoma non chiede l'accesso; su un client servono `--user` e la password nella variabile d'ambiente `IM_PASSWORD`.

| Opzione | Effetto |
|---|---|
| `--data CARTELLA` | usa un'altra cartella per configurazione, database e log |
| `--reports CARTELLA` | crea i report ed esce |
| `--screenshots CARTELLA` | salva un'immagine di ogni schermata ed esce |
| `--user NOME` | utente per `--reports` e `--screenshots` |
| `--trust IMPRONTA` | accetta il server con questa impronta al primo collegamento |
| `--forget-server` | dimentica l'impronta del server ed esce |
| `--size LxA` | dimensione della finestra o delle immagini |

## File

Accanto all'eseguibile, o in `%LOCALAPPDATA%\IndustrialMonitor` se la cartella non è scrivibile:

- `config`: `application.json`, `machines.json`, `production_lines.json`, `alarms.json`, `scenarios.json`
- `data`: database dei dati (`live.db`, `simulation.db`) e degli utenti (`users.db`, `client.db`)
- `logs`: log con rotazione
- `exports`: report e backup

Le modifiche fatte in Impostazioni vengono salvate in `application.json`. Le altre voci (macchine, turni, target, allarmi) si cambiano nei file e valgono dal riavvio. Un errore in questi file viene segnalato all'avvio con il nome del file.
