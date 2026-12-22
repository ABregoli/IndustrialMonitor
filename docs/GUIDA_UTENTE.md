# Guida all'uso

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

Registro eventi: selezionare una riga "Non riconosciuto", scegliere l'operatore, premere Riconosci.

## Report

Usano i filtri attivi e finiscono nella cartella `exports`. Da riga di comando:

```powershell
.\IndustrialMonitor.exe --reports C:\Report
```

crea tutti i report delle ultime 24 ore e termina.

| Opzione | Effetto |
|---|---|
| `--data CARTELLA` | usa un'altra cartella per configurazione, database e log |
| `--reports CARTELLA` | crea i report ed esce |
| `--screenshots CARTELLA` | salva un'immagine di ogni schermata ed esce |
| `--size LxA` | dimensione della finestra o delle immagini |

## File

Accanto all'eseguibile, o in `%LOCALAPPDATA%\IndustrialMonitor` se la cartella non è scrivibile:

- `config`: `application.json`, `machines.json`, `production_lines.json`, `alarms.json`, `scenarios.json`
- `data`: database
- `logs`: log con rotazione
- `exports`: report e backup

Le modifiche fatte in Impostazioni vengono salvate in `application.json`. Le altre voci (macchine, turni, target, allarmi) si cambiano nei file e valgono dal riavvio. Un errore in questi file viene segnalato all'avvio con il nome del file.
