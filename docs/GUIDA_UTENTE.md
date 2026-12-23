# Guida all'uso

## Accesso

Si entra con nome utente e password. Al primo avvio si crea l'amministratore, che aggiunge gli altri dalla pagina Utenti. "Esci", in basso a sinistra, torna all'accesso; su una postazione autonoma la registrazione dei dati continua. Ruoli e uso con il server: [Server, client e utenti](SERVER_CLIENT.md).

## Filtri

La barra in alto vale per tutte le schermate: stabilimento, linea, macchina, turno e periodo (1 h, 8 h, 24 h, 7 g, 30 g o date a scelta nel formato `gg/mm/aaaa hh:mm`). "Azzera filtri" torna alla situazione iniziale.

Un clic su una macchina in un grafico la seleziona ovunque; un secondo clic la deseleziona. Un clic su una scheda della Dashboard apre il dettaglio.

## Personalizzare la Dashboard

Ogni utente compone la propria. Il pulsante **Personalizza**, in alto a destra nella Dashboard, apre la sezione di modifica:

![Personalizza la Dashboard](images/dashboard_personalizza.png)

- **Aggiungere**: scegliere un widget dall'elenco e premere "Aggiungi widget". Compare in cima. Sono 29: indicatori, schede, grafici di produzione, fermi e allarmi, tabella degli allarmi attivi.
- **Spostare**: trascinare il titolo su un altro widget, oppure usare le frecce.
- **Ridimensionare**: 1/3, 1/2, 2/3 o tutta la larghezza. Indicatori e schede occupano sempre tutta la riga; sulle finestre strette 1/3 diventa 1/2.
- **Togli** rimuove il widget, **Disposizione iniziale** rimette quella di partenza.
- Niente è definitivo finché non si preme **Salva**; **Annulla** torna all'ultima salvata.

La disposizione è legata al nome utente. Con il server segue l'utente su ogni PC; se il server non risponde si usa l'ultima copia nota, e le modifiche fatte in quel momento restano solo sul PC fino al successivo accesso con il server.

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

La colonna Ordine distingue il primo allarme di un fermo ("Causa") da quelli arrivati dopo sulla stessa macchina (2°, 3°, ...), elencati subito sotto come diagnostica. Il filtro "Solo cause" nasconde le conseguenze; un clic su Macchina raggruppa per macchina. Le statistiche della pagina Allarmi contano solo le cause: [regole](CALCOLI.md#allarmi).

![Registro eventi](images/registro.png)

## Collegare le variabili di un PLC

Pagina "Variabili PLC": [istruzioni](COMUNICAZIONE.md#mappare-le-variabili-dal-programma).

## Impostazioni

Modificabili da manutentori e amministratori; gli operatori macchina le consultano. Con il server valgono per tutti, tranne il collegamento, che riguarda il singolo PC.

![Impostazioni](images/impostazioni.png)

- **Modalità**: SIMULATION usa dati generati dal programma, LIVE legge i PLC. I due storici sono in database separati.
- **Simulatore**: numero di macchine, scenario, velocità, allarmi, fermi e scarti. Gli scenari sono sei: produzione normale, condizioni ottimali, allarmi frequenti, velocità ridotta, crisi qualità, guasto sulla Linea A.
- **Soglie**: percentuali da cui gli indicatori diventano verdi e gialli.
- **Backup**: copia del database della modalità in uso, nella cartella `exports`. Con il server la copia resta sul server.
- **Collegamento di questo PC**: autonomo o client di un [server](SERVER_CLIENT.md#collegare-un-client). Vale dal riavvio.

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

Usano i filtri attivi e finiscono nella cartella `exports`, in PDF o CSV:

| Report | Contenuto |
|---|---|
| OEE per turno | indicatori e pezzi di ogni turno |
| OEE giornaliero | gli stessi dati per giornata, confrontati con il target |
| Allarmi | statistiche sulle cause e, per ogni macchina, registro con cause e conseguenze in ordine di arrivo |
| Fermi | tempo perso per causa ed elenco dei fermi |
| Comparativo | confronto fra macchine, linee e turni, con l'affidabilità di ogni macchina |

Da riga di comando:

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

## Installazione

`IndustrialMonitor-VERSIONE-setup.exe` funziona su Windows 10 e 11 a 64 bit e chiede i privilegi di amministratore. Il file non è firmato: se Windows mostra "PC protetto da Windows", scegliere "Ulteriori informazioni" e "Esegui comunque".

| Componente | Quando serve |
|---|---|
| Programma | su ogni PC, da solo o collegato a un server |
| Server | solo sul PC che raccoglie i dati per gli altri, vedere [Server e client](SERVER_CLIENT.md#installare-il-server) |
| Consenti i client nel firewall | insieme al server, se i client sono nella stessa rete |

- **Aggiornare**: chiudere il programma ed eseguire il nuovo installatore. Configurazione, database e utenti restano com'erano. Con un server aggiornare insieme server e client; prima leggere le [novità](NOVITA.md).
- **Rimuovere**: da Impostazioni di Windows, App. I dati restano in `C:\ProgramData\IndustrialMonitor` e si eliminano a mano se non servono più.
- **Passare da una copia portatile**: installare, poi, prima del primo avvio, copiare `config` e `data` dalla vecchia cartella a `C:\ProgramData\IndustrialMonitor`.
- Il programma installato usa gli stessi dati per tutti gli utenti Windows del PC, che possono quindi leggere e modificare quei file.

## File

Con il programma installato, in `C:\ProgramData\IndustrialMonitor`. Con una copia portatile, accanto all'eseguibile, o in `%LOCALAPPDATA%\IndustrialMonitor` se la cartella non è scrivibile:

- `config`: `application.json`, `machines.json`, `production_lines.json`, `alarms.json`, `scenarios.json`
- `data`: database dei dati (`live.db`, `simulation.db`) e degli utenti (`users.db`, `client.db`)
- `logs`: log con rotazione
- `exports`: report e backup

Le pagine Impostazioni, Stabilimento e Variabili PLC scrivono in questi file. Si possono anche modificare a mano, a programma chiuso. Un errore in questi file viene segnalato all'avvio con il nome del file.
