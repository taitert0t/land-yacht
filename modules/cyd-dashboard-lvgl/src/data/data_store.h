/**
 * data_store.h — single source of truth for dashboard values.
 *
 * Plain C struct + dirty-flag bitmask. Producers write values and
 * mark fields dirty; screens poll with data_store_take_dirty() and
 * update only what changed.
 *
 *   sim    producer: mock feeder timer in main_sim.c
 *   device producer: MQTT callbacks (Phase 1 port, main_cyd.cpp)
 *
 * Keep this header platform-agnostic: no SDL, no Arduino, no MQTT
 * types — just values, plus a command-out interface (function
 * pointer table) so screens can issue commands (FILL MODE, REBOOT,
 * PAUSE BLE, ...) without knowing whether the transport underneath
 * is a printf() (sim) or an MQTT publish (device).
 */

#ifndef DATA_STORE_H
#define DATA_STORE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Dirty-flag bits — one per logical field group. */
typedef enum {
    DS_DIRTY_FUEL     = 1u << 0,
    DS_DIRTY_WATER    = 1u << 1,  /* fresh + gray */
    DS_DIRTY_TEMP     = 1u << 2,  /* in / out / batt */
    DS_DIRTY_LEVEL    = 1u << 3,  /* pitch / roll */
    DS_DIRTY_BATTERY  = 1u << 4,  /* bms summary */
    DS_DIRTY_CELLS    = 1u << 5,  /* bms per-cell mV */
    DS_DIRTY_NODES    = 1u << 6,  /* system node table + self status */
    DS_DIRTY_CLOCK    = 1u << 7,
    DS_DIRTY_HISTORY  = 1u << 8,  /* temp history graph buffer */
    DS_DIRTY_ALL      = 0xFFFFFFFFu,
} ds_dirty_t;

/* SYSTEM tile / SYSTEM screen node rows, in legacy display order. */
typedef enum {
    DS_NODE_WIFI = 0,
    DS_NODE_MQTT,
    DS_NODE_FUEL,
    DS_NODE_WATER,
    DS_NODE_DOOR,
    DS_NODE_GYRO,
    DS_NODE_TEMP,
    DS_NODE_POWER,
    DS_NODE_COUNT
} ds_node_id_t;

typedef struct {
    bool online;            /* computed by producer: connected (wifi/mqtt)
                              * or lastSeen<90s AND no retained "offline" */
    uint32_t last_seen_ms;
    char fw[12];
    uint32_t uptime_s;
    int16_t rssi;            /* dBm, 0 = unknown for heartbeat-only nodes */
} ds_node_t;

#define DS_MAX_ALARMS 4

typedef struct {
    float soc_pct;           /* -1 = unknown */
    float volts;
    float amps;               /* + charging, - discharging */
    float watts;
    float temp_t1_f;
    float temp_t2_f;
    float temp_mos_f;
    float remain_ah;
    float full_ah;
    uint32_t cycles;
    float soh_pct;
    bool  chg_en;
    bool  dis_en;
    bool  balancing;
    bool  ble_up;
    bool  stale;              /* from bms JSON "stale" field */
    char  alarms[DS_MAX_ALARMS][24];
    int   alarm_count;
} ds_battery_t;

typedef struct {
    int16_t mv[8];
    int count;                /* series-group count (4S2P pack -> 4) */
    int16_t delta_mv;
    int min_idx;
    int max_idx;
} ds_cells_t;

/* --- TEMP HISTORY graph buffer (logging-design.md §6 query protocol) ---
 * Populated either by the sim's mock feeder (direct fill, no MQTT) or by
 * main_cyd.cpp's chunk-reassembly of landyacht/history/reply/<req>. Wire
 * values are int16 centi-units (raw, e.g. centi-C); DS_HIST_GAP is the
 * wire sentinel for "no data at this bucket". */
#define DS_HIST_MAX 300
#define DS_HIST_GAP ((int16_t)-32768)

typedef struct {
    int16_t  v[DS_HIST_MAX];   /* centi-units; DS_HIST_GAP = missing bucket */
    uint16_t n;                /* points currently valid (0 = nothing yet) */
    uint32_t t0;                /* epoch seconds of v[0] (already re-anchored) */
    uint32_t dt;                /* seconds between points */
    bool     complete;          /* all reply chunks for the CURRENT request arrived */
    char     series[24];        /* topic of the series this buffer holds/is loading,
                                  * e.g. "temp/inside" */
    uint8_t  window;             /* 0=24h, 1=7d, 2=30d — matches the currently
                                  * loaded/loading request, NOT necessarily what's
                                  * selected on screen until a match is confirmed */
} ds_history_t;

typedef struct {
    /* fuel */
    float fuel_pct;           /* -1 = unknown */
    bool  fuel_filling;

    /* water */
    float fresh_pct;          /* -1 = unknown */
    float gray_pct;           /* -1 = unknown */
    bool  fresh_filling;
    bool  gray_emptying;

    /* temps, deg F, -999 = unknown (mirrors legacy C-sentinel post-conversion) */
    float temp_in_f;
    float temp_out_f;
    float temp_batt_f;

    /* leveling (gyro node), degrees */
    float pitch_deg;
    float roll_deg;
    bool  gyro_zeroed;        /* latest gyro/level carried "zeroed":true */
    uint32_t gyro_level_seq;  /* bumped by the producer on EVERY gyro/level
                               * message; the LEVEL screen snapshots it on
                               * entry to know when fresh (post-entry) data
                               * has arrived ("waking gyro..." hint) */

    /* battery (JK BMS via bms-node) */
    ds_battery_t battery;
    ds_cells_t   cells;

    /* TEMP HISTORY screen (UI_SCREEN_HISTORY) */
    ds_history_t history;

    /* system nodes (WiFi, MQTT, Fuel, Water, Door, Gyro, Temp, Power) */
    ds_node_t nodes[DS_NODE_COUNT];

    /* dashboard's own link info, for the SYSTEM screen */
    char self_ip[16];
    int16_t self_rssi;
    uint32_t self_uptime_s;

    /* clock: seconds since epoch, 0 = unknown/unset (garbage-clock guard
     * in the UI checks localtime()->tm_year+1900 >= 2020, same as legacy) */
    long epoch_s;
} dashboard_values_t;

/* --- command-out interface -------------------------------------
 * sim: wired in main_sim.c to log lines + local mock-state flips.
 * device (later phase): wired to LandYachtNet MQTT publishes.
 */
typedef void (*ds_cmd_str_fn)(const char *arg);
typedef void (*ds_cmd_str2_fn)(const char *arg, const char *arg2);
typedef void (*ds_cmd_void_fn)(void);
typedef void (*ds_cmd_history_fn)(const char *series, const char *window);

typedef struct {
    ds_cmd_str_fn  fuel_command;     /* "fill_start" / "fill_stop" -> landyacht/fuel/command */
    ds_cmd_void_fn fuel_request;     /* -> landyacht/fuel/request */
    ds_cmd_str_fn  water_fresh_command; /* "fill_start"/"fill_stop" -> landyacht/water/fresh/command */
    ds_cmd_str_fn  water_gray_command;  /* "empty_start"/"empty_stop" -> landyacht/water/gray/command */
    ds_cmd_void_fn water_request;       /* -> landyacht/water/request */
    ds_cmd_void_fn gyro_reboot;      /* -> landyacht/gyro/command {"cmd":"reboot"} */
    ds_cmd_str_fn  battery_command;  /* "ble_pause" -> landyacht/battery/command */
    ds_cmd_history_fn history_request; /* series ("temp/inside"/"temp/outside"/"temp/battery"),
                                         * window ("24h"/"7d"/"30d") -> landyacht/history/request
                                         * (logging-design.md §6) */
    ds_cmd_str2_fn gyro_command;     /* ("set_zero"/"clear_zero"/"active"/"idle", axis)
                                       * -> landyacht/gyro/command {"cmd":X[,"axis":Y]}.
                                       * axis "lr"/"fb"/"both" applies to set_zero only;
                                       * NULL = omit the field (gyro fw 0.3.2 treats
                                       * absent as "both", so either side can ship first) */
    ds_cmd_void_fn wroom_setup;      /* -> landyacht/wroom/command {"cmd":"setup"} */
} data_store_commands_t;

void data_store_init(void);

/* Direct access for producers AND readers. Producers must call
 * data_store_mark_dirty() after writing. */
dashboard_values_t *data_store(void);

void data_store_mark_dirty(uint32_t bits);

/* Returns which of `bits` are currently dirty and clears them.
 * Typical screen refresh: uint32_t d = data_store_take_dirty(DS_DIRTY_ALL); */
uint32_t data_store_take_dirty(uint32_t bits);

/* Node freshness: "online" per legacy nodeOnline() = lastSeen != 0 &&
 * (now - lastSeen) < 90000ms. Producers update ds_node_t directly;
 * this is a convenience the screens use for the 90s window when the
 * producer only feeds last_seen_ms rather than a precomputed bool. */
bool data_store_node_online(ds_node_id_t node, uint32_t now_ms);

void data_store_set_commands(const data_store_commands_t *cmds);
const data_store_commands_t *data_store_commands(void);

#ifdef __cplusplus
}
#endif

#endif /* DATA_STORE_H */
