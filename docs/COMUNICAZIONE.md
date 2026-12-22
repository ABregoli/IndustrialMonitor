# Comunicazione e dati reali

## Mappare le variabili dal programma

Pagina "Variabili PLC", per manutentori e amministratori:

1. Scegliere la macchina e il protocollo, scrivere l'indirizzo del PLC e premere Collega:
   - **OPC UA**: `opc.tcp://192.168.0.10:4840`
   - **EtherNet/IP**: basta l'indirizzo IP, `192.168.0.10`. Se la CPU non è nello slot 0 aggiungere il percorso: `192.168.0.10/1,3` per lo slot 3.
   - **Schneider Modbus**: `192.168.0.10`, oppure `192.168.0.10/1` se l'unità Modbus non è 255.
   - **Siemens S7**: `192.168.0.10`, oppure `192.168.0.10/0,3` per indicare rack 0 e slot 3.
2. A sinistra aprire le cartelle del PLC. I valori si aggiornano ogni 2 secondi, utile per riconoscere la variabile giusta.
3. A destra scegliere il dato (stato, pezzi totali...) e fare clic sulla variabile a sinistra: il programma passa da solo al dato successivo. Servono lo stato e almeno due contatori fra totali, buoni e scartati.
4. Per ogni allarme premere "Aggiungi allarme", scegliere la variabile e indicare quale allarme segnala.
5. In basso scrivere quale valore del PLC corrisponde a ogni stato. Più valori si separano con la virgola.
6. Salvare. In LIVE la nuova mappatura è usata subito, altrimenti dal passaggio a LIVE.

Una variabile non visibile nell'elenco si può scrivere a mano nel campo sotto la tabella. Una cartella mostra al massimo 2000 elementi. La pagina scrive in `config/machines.json`, descritto sotto; con la versione server-client, in quello del server. I registri Modbus si configurano nel file.

Per provarla senza PLC, dopo la compilazione: `build\vs2022\tests\Release\opcua_demo_server.exe` avvia un PLC simulato su `opc.tcp://127.0.0.1:4840`, `eip_demo_server.exe` uno EtherNet/IP su `127.0.0.1`, `memory_demo_server.exe` uno Schneider e uno Siemens su `127.0.0.1`.

## Passare a LIVE

1. In `config/application.json`, `live.protocol` indica il protocollo predefinito: `modbus_tcp`, `opc_ua`, `ethernet_ip`, `schneider_modbus` oppure `siemens_s7`.
2. In `config/machines.json` compilare per ogni macchina la sezione `modbus`, `opcua`, `ethernetip`, `schneider` o `s7`. Il campo facoltativo `"protocol"` di una macchina prevale su quello predefinito, quindi lo stesso stabilimento può usare più protocolli.
3. In Impostazioni scegliere LIVE, oppure scrivere `"mode": "LIVE"` in `config/application.json`.

Le macchine non raggiungibili appaiono OFFLINE e vengono ritentate con attesa crescente. Più macchine possono condividere lo stesso gateway o server.

I file già presenti accanto all'eseguibile non vengono sostituiti dagli aggiornamenti: se manca la sezione `live.opcua` valgono i valori predefiniti riportati sotto.

## Modbus TCP: mappa registri

Questa mappa fissa va preparata nel PLC. Per leggere le variabili già presenti in un PLC Schneider usare invece "Schneider Modbus", descritto più avanti.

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

## OPC UA

Il programma legge soltanto: non scrive nulla sul PLC. Indirizzo e nodi dipendono dal progetto del PLC e si ricavano con un client come UaExpert. I nomi seguenti sono un esempio da sostituire:

```json
{
  "id": 1, "code": "M01",
  "protocol": "opc_ua",
  "opcua": {
    "endpointUrl": "opc.tcp://192.168.0.10:4840",
    "nodes": {
      "status": "ns=2;s=M01.Stato",
      "total": "ns=2;s=M01.PezziTotali",
      "good": "ns=2;s=M01.PezziBuoni",
      "speed": "ns=2;s=M01.Velocita",
      "cycle": "ns=2;s=M01.UltimoCiclo"
    },
    "statusMap": { "0": "STOPPED", "1": "RUNNING", "2": "ALARM" },
    "alarms": [
      { "node": "ns=2;s=M01.RiparoAperto", "code": 107 },
      { "node": "ns=2;s=M01.CodiciAllarme" }
    ]
  }
}
```

(Gli altri campi della macchina, come `name`, `lineId` e `oee`, restano invariati.)

| Campo | Obbligatorio | Significato |
|---|---|---|
| `nodes.status` | sì | Numero o booleano. Senza `statusMap` vale la codifica Modbus: 0 RUNNING ... 5 OFFLINE |
| `nodes.total`, `good`, `scrap` | almeno due | Contatori cumulativi; il terzo viene calcolato |
| `nodes.speed` | no | Pezzi al minuto, senza fattori di scala |
| `nodes.cycle` | no | Ultimo ciclo in secondi |
| `nodes.reason` | no | Causa del fermo, `StopReason` in `include/core/Types.h` |
| `statusMap` | no | Traduce i valori del PLC in RUNNING, STOPPED, ALARM, WARNING, MAINTENANCE, OFFLINE |
| `alarms` | no | Con `code`: allarme attivo quando il nodo è vero o diverso da zero. Senza `code`: il nodo contiene il codice, o un vettore di codici, con 0 = nessuno |

I nodi si scrivono `ns=2;s=Nome`, `ns=2;i=1001` oppure `nsu=uri-del-namespace;s=Nome`. L'ultima forma continua a funzionare anche se il server cambia la numerazione dei namespace.

Se stato, contatori o allarmi non sono leggibili o hanno qualità diversa da Good, la macchina risulta OFFLINE e il log indica il campo. Velocità, ciclo e causa del fermo illeggibili non la mettono fuori linea.

### Sicurezza

Le impostazioni in `application.json` valgono per tutti i server:

```json
"live": {
  "protocol": "opc_ua",
  "timeoutMs": 1500,
  "opcua": { "securityMode": "None", "securityPolicy": "Basic256Sha256", "username": "", "passwordVariable": "IM_OPCUA_PASSWORD", "pkiPath": "pki" }
}
```

- `securityMode`: `None`, `Sign` o `SignAndEncrypt`. Il valore iniziale `None` non cifra nulla: su una rete non isolata usare `SignAndEncrypt`.
- `securityPolicy`: `Basic256Sha256`, `Aes128_Sha256_RsaOaep` o `Aes256_Sha256_RsaPss`.
- `username`: vuoto = accesso anonimo. La password si imposta nella variabile d'ambiente indicata da `passwordVariable`, non nei file. Se il server non permette di cifrarla la connessione viene rifiutata.

Con la cifratura o con un nome utente servono i certificati, nella cartella `pki` accanto ai dati:

1. Alla prima connessione il programma crea il proprio certificato, `pki/own/cert.der`. Va reso attendibile sul PLC. `pki/own/key.der` è la chiave privata e non va condivisa.
2. Il certificato del PLC viene rifiutato e salvato in `pki/rejected`. Dopo averne verificato l'impronta, spostarlo in `pki/trusted`: il tentativo successivo riesce senza riavviare.
3. Se il certificato del PLC è firmato da un'autorità, mettere quello dell'autorità in `pki/trusted`, le eventuali autorità intermedie in `pki/issuers` e le liste di revoca in `pki/crl`.

Per i dettagli di una connessione non riuscita impostare `"logging": { "level": "debug" }`.

### Limiti

- Provato solo contro un server di test locale basato sulla stessa libreria (open62541), non contro un PLC fisico né contro server di altri produttori.
- Il primo allarme di un fermo è registrato come causa. Se più allarmi risultano già attivi nella stessa lettura, il loro ordine è quello dell'elenco delle variabili o del vettore dei codici: conviene mettere per primo il codice che il PLC segnala per primo, o usare un vettore riempito in ordine di arrivo.
- I valori sono letti a intervalli (`acquisition.pollIntervalMs`), senza sottoscrizioni OPC UA. Allarmi più brevi dell'intervallo possono sfuggire.
- Gli eventi "Alarms & Conditions" di OPC UA non sono letti.
- Il server deve permettere la richiesta degli endpoint senza cifratura, come previsto normalmente.

## EtherNet/IP

Legge per nome i tag di ControlLogix, CompactLogix, Micro800 e Omron NJ/NX. Il tipo di PLC viene riconosciuto da solo. Il programma legge soltanto.

```json
{
  "id": 1, "code": "M01",
  "protocol": "ethernet_ip",
  "ethernetip": {
    "endpointUrl": "eip://192.168.0.10",
    "nodes": {
      "status": "Pressa.Stato",
      "total": "Pressa.PezziTotali",
      "good": "Pressa.PezziBuoni",
      "speed": "Program:Main.Velocita"
    },
    "statusMap": { "0": "STOPPED", "1": "RUNNING", "2": "ALARM" },
    "alarms": [
      { "node": "Pressa.RiparoAperto", "code": 107 },
      { "node": "Pressa.ParolaAllarmi.3", "code": 105 },
      { "node": "Pressa.CodiciAllarme{4}" }
    ]
  }
}
```

I campi hanno lo stesso significato della sezione OPC UA. `endpointUrl` ha la forma `eip://host[:porta][/percorso]`; la porta predefinita è 44818. Senza percorso si usa quello solito: `1,0` (slot 0) per Logix, nessuno per Micro800, `18,indirizzo` per Omron. Per Omron scrivere l'indirizzo IP, non un nome.

| Tag | Significato |
|---|---|
| `Stato` | tag del controllore |
| `Program:Main.Stato` | tag di un programma |
| `Pressa.Zone[2].Temperatura` | campo di una struttura, elemento di un vettore |
| `Pressa.ParolaAllarmi.3` | bit 3 di un intero |
| `Pressa.CodiciAllarme{4}` | i primi quattro elementi di un vettore, per i codici di allarme |

I singoli bit di un intero non compaiono nell'elenco: scegliere la variabile e aggiungere `.3` nel campo sotto la tabella. I vettori di BOOL invece si aprono bit per bit.

### Limiti

- Provato solo con PLC simulati, non con un PLC fisico. Elenco e lettura di strutture, vettori e programmi sono stati provati con un simulatore Logix scritto per questo progetto; Micro800 e Omron solo con il simulatore di libplctag, su tag semplici.
- PLC-5, SLC 500 e MicroLogix non sono gestiti.
- Sui Logix il tag deve avere "External Access" diverso da None.
- EtherNet/IP non cifra e non chiede credenziali: tenere il PLC su una rete isolata.
- Testi, date e strutture intere non sono utilizzabili come dati.

## Schneider (Modbus TCP)

Legge parole e bit interni dei PLC Schneider con porta Ethernet. Il programma legge soltanto (funzioni 03 e 01). Modbus RTU su linea seriale non è gestito.

```json
{
  "id": 1, "code": "M01",
  "protocol": "schneider_modbus",
  "schneider": {
    "endpointUrl": "modbus://192.168.0.10",
    "nodes": { "status": "%MW0", "total": "%MW2:DINT", "good": "%MW4:DINT", "speed": "%MW6:REAL" },
    "alarms": [ { "node": "%M5", "code": 107 }, { "node": "%MW20:4" } ]
  }
}
```

`endpointUrl` ha la forma `modbus://host[:porta][/unità]`; valori predefiniti: porta 502, unità 255.

| Indirizzo | Significato |
|---|---|
| `%MW100` | parola senza segno; `%MW100:INT` con segno |
| `%MW100:DINT`, `%MW100:UDINT` | intero a 32 bit in %MW100 e %MW101 |
| `%MW100:REAL` | numero con virgola in %MW100 e %MW101 |
| `%MW100.3` | bit 3 della parola |
| `%M10` | bit interno |
| `%MW20:4` | quattro parole consecutive, per i codici di allarme |

- Nel PLC le variabili devono avere un indirizzo %MW o %M: quelle senza indirizzo non si leggono via Modbus.
- %MD e %MF non sono accettati, perché indicano parole diverse secondo il modello. Scrivere la prima parola con `:DINT` o `:REAL`.
- Nei valori a 32 bit la parola bassa è la prima. Controllare il "Valore attuale" prima di salvare.
- Modbus non fornisce i nomi: l'elenco a sinistra mostra gli indirizzi con il loro valore.

## Siemens (S7, libreria snap7)

Legge blocchi dati, merker, ingressi e uscite di S7-300, S7-400, S7-1200 e S7-1500. Il programma legge soltanto. LOGO! e S7-200 non sono gestiti.

```json
{
  "id": 2, "code": "M02",
  "protocol": "siemens_s7",
  "s7": {
    "endpointUrl": "s7://192.168.0.20",
    "nodes": { "status": "DB1.DBW0", "total": "DB1.DBD2", "good": "DB1.DBD6", "speed": "DB1.DBD10:REAL" },
    "alarms": [ { "node": "DB1.DBX14.0", "code": 107 }, { "node": "DB1.DBW20:4" } ]
  }
}
```

`endpointUrl` ha la forma `s7://host[:porta][/rack,slot]`; la porta predefinita è 102. Senza rack e slot si provano gli slot 1, 2 e 0 del rack 0.

| Indirizzo | Significato |
|---|---|
| `DB1.DBW10` | parola senza segno; `DB1.DBW10:INT` con segno |
| `DB1.DBD4` | 32 bit senza segno; `:DINT` con segno, `:REAL` con virgola |
| `DB1.DBB2` | byte |
| `DB1.DBX0.3` | bit |
| `MW20`, `M0.1`, `IW2`, `QW4` | merker, ingressi e uscite (anche `EW2`, `AW4`) |
| `DB1.DBW20:4` | quattro parole consecutive |

Su S7-1200 e S7-1500, in TIA Portal:

1. Proprietà della CPU, Protezione e sicurezza: consentire l'accesso tramite PUT/GET da partner remoti. Questo permette a qualunque dispositivo in rete di leggere e scrivere nel PLC: tenerlo su una rete isolata.
2. Proprietà del blocco dati, Attributi: togliere "Accesso ottimizzato al blocco", poi compilare e caricare.

Se non è possibile, usare OPC UA quando la CPU lo offre. Se il PLC non fornisce l'elenco dei blocchi, il programma cerca quelli da DB1 a DB999; gli altri si scrivono a mano.

`snap7.dll` deve restare nella cartella di `IndustrialMonitor.exe`: copiando il programma, copiare tutta la cartella.

### Limiti di Schneider e Siemens

Provati solo con PLC simulati, non con PLC fisici. I due protocolli non cifrano e non chiedono credenziali.

## Aggiungere una sorgente

Implementare `IDataProvider` (`connect`, `disconnect`, `read`) e restituirla in `Application::createProvider`, oppure passare una `LiveProviderFactory` al costruttore di `Application`. Database, calcoli e interfaccia non cambiano.
