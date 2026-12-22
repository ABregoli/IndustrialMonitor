-- Anagrafiche ---------------------------------------------------------------
CREATE TABLE ProductionLines (
  id INTEGER PRIMARY KEY,
  name TEXT NOT NULL,
  description TEXT NOT NULL DEFAULT '',
  active INTEGER NOT NULL DEFAULT 1
);
CREATE TABLE Machines (
  id INTEGER PRIMARY KEY,
  code TEXT NOT NULL,
  name TEXT NOT NULL,
  description TEXT NOT NULL DEFAULT '',
  line_id INTEGER NOT NULL REFERENCES ProductionLines(id),
  ideal_cycle_s REAL NOT NULL CHECK (ideal_cycle_s > 0),
  target_oee REAL NOT NULL CHECK (target_oee BETWEEN 0 AND 1),
  active INTEGER NOT NULL DEFAULT 1
);
CREATE TABLE Shifts (
  id INTEGER PRIMARY KEY,
  name TEXT NOT NULL,
  start_min INTEGER NOT NULL CHECK (start_min BETWEEN 0 AND 1439),
  end_min INTEGER NOT NULL CHECK (end_min BETWEEN 0 AND 1439),
  days_mask INTEGER NOT NULL
);
CREATE TABLE Operators (
  id INTEGER PRIMARY KEY,
  name TEXT NOT NULL,
  badge TEXT NOT NULL DEFAULT ''
);
CREATE TABLE ProductionTargets (
  machine_id INTEGER NOT NULL REFERENCES Machines(id),
  shift_id INTEGER NOT NULL REFERENCES Shifts(id),
  target_count INTEGER NOT NULL CHECK (target_count >= 0),
  PRIMARY KEY (machine_id, shift_id)
) WITHOUT ROWID;

-- Dati di processo: tutti i tempi sono in secondi di produzione pianificata --
CREATE TABLE ProductionRecords (
  id INTEGER PRIMARY KEY,
  machine_id INTEGER NOT NULL REFERENCES Machines(id),
  shift_id INTEGER NOT NULL,
  shift_date INTEGER NOT NULL,
  ts_start INTEGER NOT NULL,
  ts_end INTEGER NOT NULL,
  planned_s REAL NOT NULL CHECK (planned_s >= 0),
  operating_s REAL NOT NULL CHECK (operating_s >= 0),
  stopped_s REAL NOT NULL CHECK (stopped_s >= 0),
  alarm_s REAL NOT NULL CHECK (alarm_s >= 0),
  maintenance_s REAL NOT NULL CHECK (maintenance_s >= 0),
  offline_s REAL NOT NULL CHECK (offline_s >= 0),
  ideal_s REAL NOT NULL CHECK (ideal_s >= 0),
  total_count INTEGER NOT NULL CHECK (total_count >= 0),
  good_count INTEGER NOT NULL CHECK (good_count >= 0),
  scrap_count INTEGER NOT NULL CHECK (scrap_count >= 0),
  planned_count REAL NOT NULL CHECK (planned_count >= 0),
  CHECK (ts_end > ts_start),
  CHECK (good_count + scrap_count = total_count),
  UNIQUE (machine_id, ts_start)
);
CREATE INDEX idx_production_time ON ProductionRecords (ts_start, machine_id);

-- Aggregato orario: e' la cache usata per gli intervalli lunghi --------------
CREATE TABLE OEERecords (
  machine_id INTEGER NOT NULL REFERENCES Machines(id),
  ts_hour INTEGER NOT NULL,
  shift_id INTEGER NOT NULL,
  shift_date INTEGER NOT NULL,
  planned_s REAL NOT NULL,
  operating_s REAL NOT NULL,
  stopped_s REAL NOT NULL,
  alarm_s REAL NOT NULL,
  maintenance_s REAL NOT NULL,
  offline_s REAL NOT NULL,
  ideal_s REAL NOT NULL,
  total_count INTEGER NOT NULL,
  good_count INTEGER NOT NULL,
  scrap_count INTEGER NOT NULL,
  planned_count REAL NOT NULL,
  availability REAL GENERATED ALWAYS AS (CASE WHEN planned_s > 0 THEN operating_s / planned_s END) VIRTUAL,
  performance REAL GENERATED ALWAYS AS (CASE WHEN operating_s > 0 THEN ideal_s / operating_s END) VIRTUAL,
  quality REAL GENERATED ALWAYS AS (CASE WHEN total_count > 0 THEN CAST(good_count AS REAL) / total_count END) VIRTUAL,
  PRIMARY KEY (ts_hour, machine_id, shift_id, shift_date)
) WITHOUT ROWID;

CREATE TABLE MachineStates (
  id INTEGER PRIMARY KEY,
  machine_id INTEGER NOT NULL REFERENCES Machines(id),
  status INTEGER NOT NULL CHECK (status BETWEEN 0 AND 5),
  reason INTEGER NOT NULL DEFAULT 0,
  ts_start INTEGER NOT NULL,
  ts_end INTEGER,
  CHECK (ts_end IS NULL OR ts_end >= ts_start)
);
CREATE INDEX idx_states_time ON MachineStates (ts_start);

CREATE TABLE AlarmEvents (
  id INTEGER PRIMARY KEY,
  machine_id INTEGER NOT NULL REFERENCES Machines(id),
  code INTEGER NOT NULL,
  description TEXT NOT NULL,
  category TEXT NOT NULL,
  severity INTEGER NOT NULL CHECK (severity BETWEEN 0 AND 4),
  causes_stop INTEGER NOT NULL DEFAULT 0,
  shift_id INTEGER NOT NULL DEFAULT 0,
  ts_start INTEGER NOT NULL,
  ts_ack INTEGER,
  ts_end INTEGER,
  operator_id INTEGER,
  CHECK (ts_end IS NULL OR ts_end >= ts_start)
);
CREATE INDEX idx_alarms_time ON AlarmEvents (ts_start);
CREATE INDEX idx_alarms_machine ON AlarmEvents (machine_id, ts_start);
