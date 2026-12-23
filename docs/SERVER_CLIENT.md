# Server, client e utenti

## Modi di funzionamento

| Modo | Chi legge i PLC e conserva i dati | Dove si controllano le password |
|---|---|---|
| Postazione autonoma (predefinito) | il programma stesso | `data/users.db` su quel PC |
| Server + client | `IndustrialMonitorServer.exe` | `data/users.db` sul server |
| Client con server assente | il client, in locale | chiave conservata in `data/client.db` |

I client non leggono i PLC né il database: chiedono al server istantanee, analisi, registro e report già pronti. Indirizzi e nodi dei PLC vengono inviati solo a manutentori e amministratori che aprono "Variabili PLC"; anche in quel caso è il server a collegarsi al PLC.

Un PC senza server impostato lavora da solo: accesso, utenti, dati e mappatura delle variabili restano su quel PC. Vale anche con `"mode": "client"` se `server` è vuoto.

## Installare il server

Con l'installatore: scegliere "Server" e, se i client sono nella stessa rete, "Consenti i client nel firewall". Al termine una finestra chiede nome e password dell'amministratore del server e mostra l'impronta da annotare. Il server è un servizio di Windows (`IndustrialMonitorServer`) e parte con il PC.

- I dati sono in `C:\ProgramData\IndustrialMonitorServer`, accessibili solo agli amministratori del PC e al servizio.
- "Configura server" nel menu Start aggiunge un amministratore o ne reimposta la password e mostra di nuovo l'impronta. Il server si riavvia.
- La regola del firewall vale per la sottorete locale, su reti private o di dominio. Per client in altre sottoreti va ampliata a mano.

Senza installatore:

1. Copiare la cartella del programma sul PC server e configurare macchine e modalità in `config`.
2. Creare l'amministratore:

   ```powershell
   .\IndustrialMonitorServer.exe --admin
   ```

3. Avviare il server e annotare l'impronta mostrata:

   ```powershell
   .\IndustrialMonitorServer.exe
   ```

4. Consentire in Windows Firewall la porta TCP 47800, solo per la rete dello stabilimento.

| Opzione | Effetto |
|---|---|
| `--data CARTELLA` | usa un'altra cartella |
| `--port PORTA` | cambia porta per questa esecuzione |
| `--admin` | crea un amministratore, o ne reimposta la password se il nome esiste |
| `--fingerprint` | mostra l'impronta del certificato |

Avviato a mano, il server è un programma a console. Per avviarlo con il PC si può usare l'Utilità di pianificazione, con attivazione all'avvio del sistema.

## Collegare un client

In Impostazioni, "Collegamento di questo PC": indicare nome e porta del server, premere Client, riavviare. Al primo accesso il programma mostra l'impronta del server: va confrontata con quella mostrata sul server prima di confermare.

Voci di `config/application.json`:

```json
"network": { "mode": "client", "server": "192.168.1.10", "port": 47800, "bindAddress": "0.0.0.0", "maxClients": 32, "offlineDays": 30 }
```

| Voce | Significato |
|---|---|
| `mode` | `standalone` o `client`; ignorato dal server |
| `server`, `port` | indirizzo del server; `port` vale anche per il server |
| `bindAddress`, `maxClients` | solo server: interfaccia di ascolto e numero massimo di client |
| `offlineDays` | solo client: giorni di validità della chiave locale dopo l'ultimo accesso al server |

## Aggiornare

Server e client devono avere la stessa versione: se il protocollo è diverso, l'accesso viene rifiutato con l'invito ad aggiornare il programma. Chiudere i client, aggiornare il server, poi i client. Configurazione, database, utenti e impronta del server restano gli stessi.

## Ruoli

| Operazione | Operatore macchina | Manutentore | Amministratore |
|---|:-:|:-:|:-:|
| Consultare, esportare, creare report | sì | sì | sì |
| Riconoscere allarmi (a proprio nome) | sì | sì | sì |
| Personalizzare la propria Dashboard | sì | sì | sì |
| Modalità, variabili PLC, simulatore, soglie, backup, collegamento | no | sì | sì |
| Macchine, linee, allarmi, turni, operatori, dati generali | no | no | sì |
| Gestire gli utenti | no | no | sì |

Con il server, i permessi sono controllati dal server a ogni comando. Gli utenti non si cancellano ma si disattivano, così il registro conserva i nomi. Cambiare ruolo o disattivare un utente chiude subito le sue sessioni.

## Quando il server non risponde

- **All'accesso**: vale la chiave locale, creata sul PC all'ultimo accesso riuscito al server. Chi non è mai entrato da quel PC non può entrare. Se sul PC non c'è alcuna chiave, il programma propone di creare un amministratore locale.
- **Dopo l'accesso con la chiave locale** il PC lavora da solo con la propria configurazione: legge direttamente i PLC se è in LIVE e scrive nel proprio database. Questi dati **non** vengono poi trasferiti al server. Per tornare al server: Esci e accedere di nuovo.
- **Dashboard**: vale l'ultima disposizione ricevuta dal server. Le modifiche salvate senza server restano su quel PC e vengono sostituite al successivo accesso con il server.
- **Durante l'uso**: il client avvisa, ritenta e riprende da solo la sessione. Se il server è stato riavviato chiede un nuovo accesso.
- Se una password viene cambiata sul server o l'utente disattivato, la vecchia chiave locale resta valida senza rete fino alla scadenza, oppure fino al primo tentativo con il server collegato, che la cancella.

## Sicurezza

- Le password non vengono salvate. Resta una chiave derivata con PBKDF2-HMAC-SHA256, 600.000 iterazioni e sale casuale.
- Dopo 5 errori l'utente viene bloccato per 30 secondi, che raddoppiano a ogni errore successivo fino a 15 minuti.
- Il collegamento usa TLS 1.2 con certificato autofirmato, riconosciuto dall'impronta. Se il certificato cambia, l'accesso viene bloccato senza ripiegare sulla chiave locale. Dopo una sostituzione voluta del server: `.\IndustrialMonitor.exe --forget-server`.
- La chiave privata del server è in `data/server.pem`, leggibile solo da chi l'ha creata, dagli amministratori di Windows e dal sistema.
- Chi può scrivere nella cartella dei dati può sostituire i database: su PC condivisi va protetta con i permessi di Windows.
