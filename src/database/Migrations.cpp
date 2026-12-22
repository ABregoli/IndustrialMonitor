#include <string>

#include "Migrations.generated.h"
#include "database/Database.h"
#include "logging/Log.h"

namespace im {

int latestSchemaVersion() { return static_cast<int>(std::size(generated::kMigrations)); }

int migrate(Database& db) {
    int version = 0;
    {
        auto st = db.prepare("PRAGMA user_version");
        if (st.step()) version = st.integer(0);
    }
    if (version > latestSchemaVersion())
        throw DatabaseError("Il database e' stato creato da una versione piu' recente del programma (schema " + std::to_string(version) + ")", 0);
    for (; version < latestSchemaVersion(); ++version) {
        const auto& m = generated::kMigrations[version];
        db.transaction([&] {
            db.exec(m.sql);
            db.exec("PRAGMA user_version=" + std::to_string(version + 1));
        });
        log::info("database", "migrazione applicata versione={} file={}", version + 1, m.name);
    }
    return version;
}

}  // namespace im
