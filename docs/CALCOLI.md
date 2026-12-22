# Calcoli

## OEE

```
OEE          = Availability x Performance x Quality
Availability = tempo operativo / tempo pianificato
Performance  = tempo ciclo ideale x pezzi totali / tempo operativo
Quality      = pezzi buoni / pezzi totali
```

Il tempo pianificato è quello del turno senza le pause. Per ogni macchina, in `machines.json`:

| Parametro | Effetto |
|---|---|
| `idealCycleSec` | tempo ciclo ideale |
| `target...` | obiettivi dei quattro indici |
| `capPerformance` | limita Performance al 100% |
| `maintenanceIsPlanned` | la manutenzione non riduce Availability |
| `offlineIsDowntime` | il tempo senza collegamento conta come fermo |
| `warningIsOperating` | lo stato WARNING conta come marcia |

### Casi limite

| Situazione | Risultato |
|---|---|
| Nessun tempo pianificato | N/D per tutti gli indici |
| Pianificata ma mai in marcia | Availability 0, OEE 0 |
| In marcia senza pezzi | Performance 0, OEE 0, Quality N/D |

### Aggregazioni

Linee, turni e periodi si calcolano sommando tempi e pezzi e applicando poi la formula: non è mai una media di percentuali. "Attuale" è l'ultima ora.

## Allarmi

### Causa e conseguenze

Gli allarmi di ogni macchina sono raccolti in catene. Il primo è la **causa**, i successivi sono **conseguenze**: restano nel registro in ordine di arrivo (2°, 3°, ...) ma non entrano in alcuna statistica. Le macchine sono indipendenti.

- Un nuovo allarme entra nella catena aperta se la macchina è ferma e almeno un allarme della catena è ancora attivo, oppure se arriva entro 60 secondi dall'ultimo evento della catena.
- La catena finisce quando la macchina riparte e i suoi allarmi sono rientrati. Un preavviso rimasto acceso mentre la macchina lavora non si prende i guasti che arrivano più tardi.
- Se la causa è un preavviso senza fermo e una conseguenza ferma la macchina, il fermo è attribuito alla causa. La durata della causa arriva fino alla fine dell'ultima conseguenza con fermo.
- Tutta la catena appartiene al turno della causa.
- Allarmi trovati attivi nella stessa lettura hanno lo stesso orario: l'ordine è quello in cui li fornisce il PLC, vedi [Comunicazione](COMUNICAZIONE.md#mappare-le-variabili-dal-programma).
- Gli allarmi registrati prima della versione 1.2 restano tutti cause.

### Indicatori

Tutti calcolati sulle sole cause.

- **MTTR** = durata totale dei fermi causati da allarmi / numero di quei fermi
- **MTBF** = tempo operativo / numero di allarmi con fermo
- **Tempo medio di risoluzione** = media sulle cause risolte, anche senza fermo
- **Ricorrente** = almeno 5 ripetizioni in 24 ore sulla stessa macchina

## Priorità di intervento

Regole deterministiche sulle perdite del periodo. Il guadagno in punti OEE è una stima: ipotizza di dimezzare una causa di fermo o di riportare la macchina al target, a parità del resto.
