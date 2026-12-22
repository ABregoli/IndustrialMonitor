-- Indici parziali: la chiusura degli eventi rimasti aperti dopo un arresto
-- anomalo e la ricerca degli allarmi attivi non scandiscono lo storico.
CREATE INDEX idx_states_open ON MachineStates (machine_id) WHERE ts_end IS NULL;
CREATE INDEX idx_alarms_open ON AlarmEvents (machine_id) WHERE ts_end IS NULL;
