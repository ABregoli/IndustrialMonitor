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

- **MTTR** = durata totale dei fermi causati da allarmi / numero di quegli allarmi
- **MTBF** = tempo operativo / numero di allarmi con fermo
- **Tempo medio di risoluzione** = media su tutti gli allarmi risolti, anche senza fermo
- **Ricorrente** = almeno 5 ripetizioni in 24 ore sulla stessa macchina

## Priorità di intervento

Regole deterministiche sulle perdite del periodo. Il guadagno in punti OEE è una stima: ipotizza di dimezzare una causa di fermo o di riportare la macchina al target, a parità del resto.
