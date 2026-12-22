#include "database/Repository.h"

#include <cmath>
#include <optional>
#include <stdexcept>

#include "core/Time.h"

namespace im {

struct Repository::Cached {
    std::optional<Statement> insertProduction, upsertHour, upsertState, upsertAlarm;
};

Repository::Repository(Database& db) : db_(db), cached_(std::make_unique<Cached>()) {}
Repository::~Repository() = default;

std::string validate(const ProductionRecord& r) {
    const auto& s = r.sums;
    if (r.machineId <= 0) return "macchina mancante";
    if (r.end <= r.start) return "intervallo vuoto o negativo";
    for (double v : {s.plannedS, s.operatingS, s.stoppedS, s.alarmS, s.maintenanceS, s.offlineS, s.idealS, s.total, s.good, s.scrap, s.plannedCount})
        if (!std::isfinite(v) || v < 0) return "valore negativo o non numerico";
    const double length = static_cast<double>(r.end - r.start) / 1000.0 + 0.01;
    if (s.plannedS > length || s.operatingS > length) return "tempi superiori alla durata dell'intervallo";
    if (std::abs(s.good + s.scrap - s.total) > 0.5) return "buoni + scarti diverso dal totale";
    return {};
}

namespace {
// Colonne nello stesso ordine per ProductionRecords e OEERecords.
void bindSums(Statement& st, int i, const OeeSums& s) {
    st.bind(i, s.plannedS).bind(i + 1, s.operatingS).bind(i + 2, s.stoppedS).bind(i + 3, s.alarmS)
        .bind(i + 4, s.maintenanceS).bind(i + 5, s.offlineS).bind(i + 6, s.idealS)
        .bind(i + 7, static_cast<std::int64_t>(std::llround(s.total)))
        .bind(i + 8, static_cast<std::int64_t>(std::llround(s.good)))
        .bind(i + 9, static_cast<std::int64_t>(std::llround(s.scrap)))
        .bind(i + 10, s.plannedCount);
}

constexpr const char* kSumColumns =
    "SUM(planned_s),SUM(operating_s),SUM(stopped_s),SUM(alarm_s),SUM(maintenance_s),SUM(offline_s),"
    "SUM(ideal_s),SUM(total_count),SUM(good_count),SUM(scrap_count),SUM(planned_count)";

OeeSums readSums(const Statement& st, int i) {
    OeeSums s;
    s.plannedS = st.real(i);
    s.operatingS = st.real(i + 1);
    s.stoppedS = st.real(i + 2);
    s.alarmS = st.real(i + 3);
    s.maintenanceS = st.real(i + 4);
    s.offlineS = st.real(i + 5);
    s.idealS = st.real(i + 6);
    s.total = st.real(i + 7);
    s.good = st.real(i + 8);
    s.scrap = st.real(i + 9);
    s.plannedCount = st.real(i + 10);
    return s;
}

constexpr const char* kAlarmColumns =
    "id,machine_id,code,description,category,severity,causes_stop,shift_id,ts_start,ts_ack,ts_end,operator_id,cause_id,sequence";

AlarmEvent readAlarm(const Statement& st) {
    AlarmEvent e;
    e.id = st.int64(0);
    e.machineId = st.integer(1);
    e.code = st.integer(2);
    e.description = st.text(3);
    e.category = st.text(4);
    e.severity = static_cast<AlarmSeverity>(st.integer(5));
    e.causesStop = st.integer(6) != 0;
    e.shiftId = st.integer(7);
    e.start = st.int64(8);
    e.ack = st.optionalInt64(9);
    e.end = st.optionalInt64(10);
    e.operatorId = st.isNull(11) ? 0 : st.integer(11);
    e.causeId = st.int64(12);
    e.sequence = st.integer(13);
    return e;
}
}  // namespace

void Repository::syncConfiguration(const AppConfig& c, const std::vector<MachineConfig>& machines) {
    db_.transaction([&] {
        db_.exec("UPDATE ProductionLines SET active=0; UPDATE Machines SET active=0;");
        auto line = db_.prepare(
            "INSERT INTO ProductionLines(id,name,description,active) VALUES(?,?,?,1) "
            "ON CONFLICT(id) DO UPDATE SET name=excluded.name,description=excluded.description,active=1");
        for (const auto& l : c.lines) line.bind(1, l.id).bind(2, l.name).bind(3, l.description).execute();

        auto machine = db_.prepare(
            "INSERT INTO Machines(id,code,name,description,line_id,ideal_cycle_s,target_oee,active) VALUES(?,?,?,?,?,?,?,1) "
            "ON CONFLICT(id) DO UPDATE SET code=excluded.code,name=excluded.name,description=excluded.description,"
            "line_id=excluded.line_id,ideal_cycle_s=excluded.ideal_cycle_s,target_oee=excluded.target_oee,active=1");
        for (const auto& m : machines)
            machine.bind(1, m.id).bind(2, m.code).bind(3, m.name).bind(4, m.description).bind(5, m.lineId)
                .bind(6, m.oee.idealCycleSec).bind(7, m.oee.targetOee).execute();

        auto shift = db_.prepare(
            "INSERT INTO Shifts(id,name,start_min,end_min,days_mask) VALUES(?,?,?,?,?) "
            "ON CONFLICT(id) DO UPDATE SET name=excluded.name,start_min=excluded.start_min,end_min=excluded.end_min,days_mask=excluded.days_mask");
        for (const auto& s : c.shifts)
            shift.bind(1, s.id).bind(2, s.name).bind(3, s.startMin).bind(4, s.endMin).bind(5, static_cast<int>(s.daysMask)).execute();

        auto op = db_.prepare(
            "INSERT INTO Operators(id,name,badge) VALUES(?,?,?) ON CONFLICT(id) DO UPDATE SET name=excluded.name,badge=excluded.badge");
        for (const auto& o : c.operators) op.bind(1, o.id).bind(2, o.name).bind(3, o.badge).execute();

        auto target = db_.prepare(
            "INSERT INTO ProductionTargets(machine_id,shift_id,target_count) VALUES(?,?,?) "
            "ON CONFLICT(machine_id,shift_id) DO UPDATE SET target_count=excluded.target_count");
        for (const auto& m : machines)
            for (const auto& s : c.shifts) target.bind(1, m.id).bind(2, s.id).bind(3, m.shiftTarget).execute();
    });
}

void Repository::insertProduction(const ProductionRecord& r) {
    if (const auto error = validate(r); !error.empty()) throw std::invalid_argument("Record di produzione scartato: " + error);
    if (!cached_->insertProduction) {
        cached_->insertProduction.emplace(db_.prepare(
            "INSERT INTO ProductionRecords(machine_id,shift_id,shift_date,ts_start,ts_end,planned_s,operating_s,stopped_s,alarm_s,"
            "maintenance_s,offline_s,ideal_s,total_count,good_count,scrap_count,planned_count) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
        cached_->upsertHour.emplace(db_.prepare(
            "INSERT INTO OEERecords(machine_id,ts_hour,shift_id,shift_date,planned_s,operating_s,stopped_s,alarm_s,maintenance_s,"
            "offline_s,ideal_s,total_count,good_count,scrap_count,planned_count) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
            "ON CONFLICT(ts_hour,machine_id,shift_id,shift_date) DO UPDATE SET "
            "planned_s=planned_s+excluded.planned_s,operating_s=operating_s+excluded.operating_s,"
            "stopped_s=stopped_s+excluded.stopped_s,alarm_s=alarm_s+excluded.alarm_s,"
            "maintenance_s=maintenance_s+excluded.maintenance_s,offline_s=offline_s+excluded.offline_s,"
            "ideal_s=ideal_s+excluded.ideal_s,total_count=total_count+excluded.total_count,"
            "good_count=good_count+excluded.good_count,scrap_count=scrap_count+excluded.scrap_count,"
            "planned_count=planned_count+excluded.planned_count"));
    }
    auto& a = *cached_->insertProduction;
    a.bind(1, r.machineId).bind(2, r.shiftId).bind(3, r.shiftDate).bind(4, r.start).bind(5, r.end);
    bindSums(a, 6, r.sums);
    a.execute();
    auto& h = *cached_->upsertHour;
    h.bind(1, r.machineId).bind(2, r.start / timeutil::kHour * timeutil::kHour).bind(3, r.shiftId).bind(4, r.shiftDate);
    bindSums(h, 5, r.sums);
    h.execute();
}

void Repository::upsertState(const StateRecord& r) {
    if (!cached_->upsertState)
        cached_->upsertState.emplace(db_.prepare(
            "INSERT INTO MachineStates(id,machine_id,status,reason,ts_start,ts_end) VALUES(?,?,?,?,?,?) "
            "ON CONFLICT(id) DO UPDATE SET ts_end=excluded.ts_end"));
    cached_->upsertState->bind(1, r.id).bind(2, r.machineId).bind(3, static_cast<int>(r.status)).bind(4, static_cast<int>(r.reason))
        .bind(5, r.start).bind(6, r.end).execute();
}

void Repository::upsertAlarm(const AlarmEvent& e) {
    if (!cached_->upsertAlarm)
        cached_->upsertAlarm.emplace(db_.prepare(
            "INSERT INTO AlarmEvents(id,machine_id,code,description,category,severity,causes_stop,shift_id,ts_start,ts_ack,ts_end,operator_id,cause_id,sequence) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET ts_ack=excluded.ts_ack,ts_end=excluded.ts_end,operator_id=excluded.operator_id"));
    auto& st = *cached_->upsertAlarm;
    st.bind(1, e.id).bind(2, e.machineId).bind(3, e.code).bind(4, e.description).bind(5, e.category)
        .bind(6, static_cast<int>(e.severity)).bind(7, e.causesStop ? 1 : 0).bind(8, e.shiftId).bind(9, e.start)
        .bind(10, e.ack).bind(11, e.end);
    if (e.operatorId) st.bind(12, e.operatorId); else st.bindNull(12);
    st.bind(13, e.causeId).bind(14, e.sequence);
    st.execute();
}

void Repository::closeDangling() {
    const TimeMs last = lastRecordedTime();
    db_.transaction([&] {
        for (const char* table : {"MachineStates", "AlarmEvents"})
            db_.prepare("UPDATE " + std::string(table) + " SET ts_end=MAX(ts_start,?) WHERE ts_end IS NULL").bind(1, last).execute();
    });
}

void Repository::purgeBefore(TimeMs ts) {
    db_.transaction([&] {
        db_.prepare("DELETE FROM ProductionRecords WHERE ts_start<?").bind(1, ts).execute();
        db_.prepare("DELETE FROM OEERecords WHERE ts_hour<?").bind(1, ts / timeutil::kHour * timeutil::kHour).execute();
        db_.prepare("DELETE FROM MachineStates WHERE ts_end<?").bind(1, ts).execute();
        db_.prepare("DELETE FROM AlarmEvents WHERE ts_end<?").bind(1, ts).execute();
    });
}

namespace {
std::int64_t scalar(Database& db, const char* sql) {
    auto st = db.prepare(sql);
    return st.step() ? st.int64(0) : 0;
}
}  // namespace

TimeMs Repository::lastRecordedTime() {
    return scalar(db_, "SELECT COALESCE(MAX(ts_end),0) FROM (SELECT ts_end FROM ProductionRecords ORDER BY ts_start DESC LIMIT 500)");
}
std::int64_t Repository::maxStateId() { return scalar(db_, "SELECT COALESCE(MAX(id),0) FROM MachineStates"); }
std::int64_t Repository::maxAlarmId() { return scalar(db_, "SELECT COALESCE(MAX(id),0) FROM AlarmEvents"); }
std::int64_t Repository::productionRecordCount() { return scalar(db_, "SELECT COUNT(*) FROM ProductionRecords"); }

std::vector<GroupedSums> Repository::groupedSums(TimeMs from, TimeMs to, TimeMs bucketMs, int shiftId, bool hourly) {
    // L'offset locale allinea gli intervalli di piu' ore alla mezzanotte locale.
    const TimeMs offset = timeutil::utcOffset(from);
    const std::string ts = hourly ? "ts_hour" : "ts_start";
    auto st = db_.prepare("SELECT machine_id,shift_id,((" + ts + "+?1)/?2)*?2-?1 AS bucket," + kSumColumns + " FROM " +
                          (hourly ? "OEERecords" : "ProductionRecords") + " WHERE " + ts + ">=?3 AND " + ts + "<?4 AND (?5=0 OR shift_id=?5)" +
                          " GROUP BY bucket,machine_id,shift_id ORDER BY bucket");
    st.bind(1, offset).bind(2, bucketMs).bind(3, hourly ? from / timeutil::kHour * timeutil::kHour : from).bind(4, to).bind(5, shiftId);
    std::vector<GroupedSums> out;
    while (st.step()) out.push_back({st.integer(0), st.integer(1), st.int64(2), readSums(st, 3)});
    return out;
}

std::vector<ShiftSums> Repository::shiftSums(TimeMs from, TimeMs to, int shiftId) {
    auto st = db_.prepare(std::string("SELECT shift_date,shift_id,machine_id,") + kSumColumns +
                          " FROM OEERecords WHERE ts_hour>=?1 AND ts_hour<?2 AND (?3=0 OR shift_id=?3)"
                          " GROUP BY shift_date,shift_id,machine_id ORDER BY shift_date,shift_id,machine_id");
    st.bind(1, from / timeutil::kHour * timeutil::kHour).bind(2, to).bind(3, shiftId);
    std::vector<ShiftSums> out;
    while (st.step()) out.push_back({st.integer(0), st.integer(1), st.integer(2), readSums(st, 3)});
    return out;
}

std::vector<StateRecord> Repository::states(TimeMs from, TimeMs to) {
    auto st = db_.prepare(
        "SELECT id,machine_id,status,reason,ts_start,ts_end FROM MachineStates "
        "WHERE ts_start<?2 AND (ts_end IS NULL OR ts_end>?1) ORDER BY ts_start");
    st.bind(1, from).bind(2, to);
    std::vector<StateRecord> out;
    while (st.step())
        out.push_back({st.int64(0), st.integer(1), static_cast<MachineStatus>(st.integer(2)), static_cast<StopReason>(st.integer(3)),
                       st.int64(4), st.optionalInt64(5)});
    return out;
}

std::vector<AlarmEvent> Repository::alarms(TimeMs from, TimeMs to, int shiftId) {
    auto st = db_.prepare(std::string("SELECT ") + kAlarmColumns +
                          " FROM AlarmEvents WHERE ts_start>=?1 AND ts_start<?2 AND (?3=0 OR shift_id=?3) ORDER BY ts_start,id");
    st.bind(1, from).bind(2, to).bind(3, shiftId);
    std::vector<AlarmEvent> out;
    while (st.step()) out.push_back(readAlarm(st));
    return out;
}

AlarmPage Repository::alarmPage(const AlarmQuery& q, TimeMs now) {
    std::string where = " WHERE ts_start>=?1 AND ts_start<?2 AND (?3=0 OR shift_id=?3) AND (?4<0 OR severity=?4)";
    switch (q.state) {
        case 0: where += " AND ts_end IS NULL AND ts_ack IS NULL"; break;
        case 1: where += " AND ts_end IS NULL AND ts_ack IS NOT NULL"; break;
        case 2: where += " AND ts_end IS NOT NULL"; break;
        default: break;
    }
    if (q.causesOnly) where += " AND cause_id=0";
    if (!q.machineIds.empty()) {
        where += " AND machine_id IN (";
        for (std::size_t i = 0; i < q.machineIds.size(); ++i) where += (i ? "," : "") + std::to_string(q.machineIds[i]);
        where += ")";
    }
    std::string pattern;
    if (!q.text.empty()) {
        for (char c : q.text) { if (c == '%' || c == '_' || c == '\\') pattern += '\\'; pattern += c; }
        pattern = "%" + pattern + "%";
        where +=
            " AND (description LIKE ?5 ESCAPE '\\' OR category LIKE ?5 ESCAPE '\\' OR CAST(code AS TEXT) LIKE ?5 ESCAPE '\\'"
            " OR machine_id IN (SELECT id FROM Machines WHERE code LIKE ?5 ESCAPE '\\' OR name LIKE ?5 ESCAPE '\\')"
            " OR operator_id IN (SELECT id FROM Operators WHERE name LIKE ?5 ESCAPE '\\'))";
    }
    const auto bindWhere = [&](Statement& st) {
        st.bind(1, q.from).bind(2, q.to).bind(3, q.shiftId).bind(4, q.severity);
        if (!pattern.empty()) st.bind(5, pattern);
    };
    AlarmPage page;
    {
        auto st = db_.prepare("SELECT COUNT(*) FROM AlarmEvents" + where);
        bindWhere(st);
        if (st.step()) page.totalCount = st.integer(0);
    }
    // Le catene restano unite e la causa precede le conseguenze, in ordine di arrivo.
    const std::string chain = "CASE cause_id WHEN 0 THEN id ELSE cause_id END";
    std::string order;
    switch (q.sort) {
        case AlarmSort::Start: order = chain; break;  // gli id seguono il tempo
        case AlarmSort::Machine: order = "(SELECT code FROM Machines m WHERE m.id=machine_id)"; break;
        case AlarmSort::Code: order = "code"; break;
        case AlarmSort::Description: order = "description"; break;
        case AlarmSort::Severity: order = "severity"; break;
        case AlarmSort::State: order = "CASE WHEN ts_end IS NOT NULL THEN 2 WHEN ts_ack IS NOT NULL THEN 1 ELSE 0 END"; break;
        case AlarmSort::End: order = "ts_end"; break;
        case AlarmSort::Duration: order = "COALESCE(ts_end,?8)-ts_start"; break;
        case AlarmSort::Operator: order = "(SELECT name FROM Operators o WHERE o.id=operator_id)"; break;
    }
    auto st = db_.prepare(std::string("SELECT ") + kAlarmColumns + " FROM AlarmEvents" + where + " ORDER BY " + order +
                          (q.descending ? " DESC" : " ASC") + "," + chain + " DESC,sequence LIMIT ?6 OFFSET ?7");
    bindWhere(st);
    st.bind(6, q.limit).bind(7, q.offset);
    if (q.sort == AlarmSort::Duration) st.bind(8, now);
    while (st.step()) page.events.push_back(readAlarm(st));
    return page;
}

}  // namespace im
