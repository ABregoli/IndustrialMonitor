-- Catene di allarmi: il primo e' la causa (cause_id = 0, sequence = 1), i successivi
-- sono conseguenze e indicano la causa e l'ordine di arrivo. Gli allarmi gia'
-- registrati restano tutti cause, come venivano contati finora.
ALTER TABLE AlarmEvents ADD COLUMN cause_id INTEGER NOT NULL DEFAULT 0;
ALTER TABLE AlarmEvents ADD COLUMN sequence INTEGER NOT NULL DEFAULT 1;
