#pragma once

/*
 * gt5p_garage_repair.h -- Scan and repair glitched GT5 t_garage rows in GT5.0.
 *
 * Background (#64, #73, #98, #105):
 * GT5 stores its garage SQLite 3 database unencrypted as chunk 2 of GT5.0
 * (split across GT5.0, GT5.1, ... at 2 MiB boundaries when larger).
 * When cars were inserted into a 2.xx t_garage table with the older 1.x
 * 23-column schema, all 10 GT5 2.00+ columns (riding_order, slot_id,
 * carparameterB, carparameterC, cp_commentA/B/C, invalid, length,
 * car_category) are NULL while the 679-byte carparameter blob is intact.
 * Because t_garage_version is already 16, 2.11's one-time migration never
 * re-runs, so Garage2.getCar() returns nil on those rows and aborts Adhoc
 * (Garage2.ad:122 vanilla / Garage2.ad:75 Master Mod).
 *
 * Repair populates the NULL 2.00+ columns losslessly from carparameter and
 * removes any truly unrecoverable rows whose carparameter blob is NULL/empty.
 * Uses Windows' built-in winsqlite3.dll dynamically on demand (zero startup
 * or runtime cost).
 */

#include <string>
#include <vector>

struct Gt5pGlitchedCar {
    int garage_id = 0;
    std::string name;
    bool repairable = true; /* true: NULL 2.00+ cols; false: missing carparameter */
};

struct Gt5pGarageScanResult {
    bool ok = false;
    bool found_save = false;
    int total_cars = 0;
    int repairable_count = 0;
    int unrecoverable_count = 0;
    std::vector<Gt5pGlitchedCar> cars;
    std::string error;
};

struct Gt5pGarageRepairResult {
    bool ok = false;
    int repaired_count = 0;
    int removed_count = 0;
    std::wstring backup_dir;
    std::string error;
};

/* Scan a single save directory (e.g. .../savedata/BCUS98114-GAME). */
Gt5pGarageScanResult gt5p_garage_scan(const std::wstring& save_dir);

/* Back up and repair a single save directory. If hdd1_dir is non-empty,
 * removes cached game*.db files there so GT5 rebuilds from the repaired save
 * on the next boot. */
Gt5pGarageRepairResult gt5p_garage_repair(const std::wstring& save_dir,
                                          const std::wstring& hdd1_dir);
