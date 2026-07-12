/**
 * main_sim.c — native simulator entry point (env:sim only).
 *
 * Opens an SDL2 window via LVGL 9's built-in SDL driver and runs
 * the dashboard UI at either target size. Screens are built once by
 * ui_nav_init() (main/level/fuel/water/battery/system); a mock
 * feeder timer stands in for the future MQTT producer, and the
 * data_store command interface is wired to printf() + local state
 * flips (device wiring to MQTT is a later phase).
 *
 * Usage:
 *   ./program [--size small|large] [--screenshot out.bmp] [--run-for MS]
 *             [--static] [--screen main|level|fuel|water|battery|system|modebar]
 *
 *   --size        small = 320x240 (CYD), large = 800x480 (S3 panel).
 *                 Default: small.
 *   --screenshot  render one frame, dump it as a 24-bit BMP, exit 0.
 *   --run-for     exit 0 after MS milliseconds (CI / smoke tests).
 *                 Without it the window runs until closed.
 *   --static      freeze the mock feeder at fixed demo values instead
 *                 of animating, for reproducible screenshots.
 *   --screen      navigate to this screen before the first frame
 *                 (used together with --screenshot). "modebar" is an
 *                 alias for "main" (the mode-bar SOON buttons live on
 *                 the MAIN screen, not a dedicated screen). "history" is
 *                 the TEMP HISTORY drill-down (reached by tapping TEMP
 *                 on MAIN); its mock feeder synthesizes data on request,
 *                 no MQTT round-trip needed to demo it.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <math.h>

#include "lvgl.h"

#include "ui/ui_scale.h"
#include "ui/ui_nav.h"
#include "ui/ui_sleep.h"
#include "ui/ui_level.h"    /* sim-only calibrate-dialog screenshot hook */
#include "data/data_store.h"

/*----------------------------------------------------------
 * Tick source
 *--------------------------------------------------------*/

static uint32_t tick_cb(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* Backlight stub — no panel on the desktop; log the level so the sleep
 * state machine (60s dim / 120s off / [zz]) is observable in the sim. */
static void sim_backlight(uint8_t level)
{
    printf("[backlight] level=%u%s\n", (unsigned)level,
           level == 0 ? " (screen off + input shield up)" : "");
}

/*----------------------------------------------------------
 * Command-out interface: sim wires commands to log lines + local
 * mock-state flips (contract's requested demo behavior for FILL
 * MODE). Device (later phase) wires these to LandYachtNet publishes.
 *--------------------------------------------------------*/

static void cmd_fuel_command(const char *arg)
{
    printf("[mqtt-out] landyacht/fuel/command -> {\"cmd\":\"%s\"}\n", arg);
    data_store()->fuel_filling = (strcmp(arg, "fill_start") == 0);
    data_store_mark_dirty(DS_DIRTY_FUEL);
}

static void cmd_fuel_request(void)
{
    printf("[mqtt-out] landyacht/fuel/request -> {}\n");
}

static void cmd_water_fresh_command(const char *arg)
{
    printf("[mqtt-out] landyacht/water/fresh/command -> {\"cmd\":\"%s\"}\n", arg);
    data_store()->fresh_filling = (strcmp(arg, "fill_start") == 0);
    data_store_mark_dirty(DS_DIRTY_WATER);
}

static void cmd_water_gray_command(const char *arg)
{
    printf("[mqtt-out] landyacht/water/gray/command -> {\"cmd\":\"%s\"}\n", arg);
    data_store()->gray_emptying = (strcmp(arg, "empty_start") == 0);
    data_store_mark_dirty(DS_DIRTY_WATER);
}

static void cmd_water_request(void)
{
    printf("[mqtt-out] landyacht/water/request -> {}\n");
}

static void cmd_gyro_reboot(void)
{
    printf("[mqtt-out] landyacht/gyro/command -> {\"cmd\":\"reboot\"}\n");
}

/* Gyro duty-cycle + zero commands (topic contract, leveling-gyro build).
 * The sim fakes the node's observable response: set_zero/clear_zero flip
 * the zeroed flag that gyro/level would echo back. active/idle are lease
 * bookkeeping on the real node — log-only here (the mock feeder keeps
 * publishing regardless; sim has no sleep to model). */
static void cmd_gyro_command(const char *arg, const char *axis)
{
    if(axis)
        printf("[mqtt-out] landyacht/gyro/command -> {\"cmd\":\"%s\",\"axis\":\"%s\"}\n",
               arg, axis);
    else
        printf("[mqtt-out] landyacht/gyro/command -> {\"cmd\":\"%s\"}\n", arg);
    if(strcmp(arg, "set_zero") == 0) {
        data_store()->gyro_zeroed = true;
        data_store_mark_dirty(DS_DIRTY_LEVEL);
    }
    else if(strcmp(arg, "clear_zero") == 0) {
        data_store()->gyro_zeroed = false;
        data_store_mark_dirty(DS_DIRTY_LEVEL);
    }
}

static void cmd_wroom_setup(void)
{
    printf("[mqtt-out] landyacht/wroom/command -> {\"cmd\":\"setup\"}\n");
}

static void cmd_battery_command(const char *arg)
{
    printf("[mqtt-out] landyacht/battery/command -> {\"cmd\":\"%s\"}\n", arg);
    if(strcmp(arg, "ble_pause") == 0) {
        data_store()->battery.ble_up = false;
        data_store_mark_dirty(DS_DIRTY_BATTERY);
    }
}

/* Sim stand-in for the brain's history query/reply (logging-design.md §6):
 * no MQTT round-trip here, just synthesize a plausible day/night series
 * straight into data_store()->history so UI_SCREEN_HISTORY is fully
 * demoable without a brain node. Real device port (main_cyd.cpp) does the
 * actual MQTT request + chunk reassembly. */
#define LY_TWO_PI 6.28318530718f

static void cmd_history_request(const char *series, const char *window)
{
    printf("[mqtt-out] landyacht/history/request -> {\"series\":\"%s\",\"window\":\"%s\"}\n",
           series, window);

    dashboard_values_t *v = data_store();
    ds_history_t *h = &v->history;

    uint32_t span_s;
    uint8_t win_idx;
    if(strcmp(window, "7d") == 0)       { span_s = 7UL * 86400UL;  win_idx = 1; }
    else if(strcmp(window, "30d") == 0) { span_s = 30UL * 86400UL; win_idx = 2; }
    else                                 { span_s = 24UL * 3600UL; win_idx = 0; }

    uint32_t dt = span_s / DS_HIST_MAX;
    if(dt < 1) dt = 1;
    time_t now = time(NULL);
    uint32_t t0 = (uint32_t)now - (uint32_t)(DS_HIST_MAX - 1) * dt;

    /* Per-series baseline/amplitude so IN/OUT/BATT read as distinct but
     * plausible camper temps (Celsius, matching the real wire unit). */
    float base_c = 18.0f, amp_c = 6.0f;
    if(strcmp(series, "temp/outside") == 0)      { base_c = 14.0f; amp_c = 9.0f; }
    else if(strcmp(series, "temp/battery") == 0) { base_c = 25.0f; amp_c = 3.0f; }

    /* Day/night sine with a fixed 24h period regardless of window (so 7d/30d
     * views show several visible cycles) + a little per-sample noise. */
    for(int i = 0; i < DS_HIST_MAX; i++) {
        float t_s = (float)(i * dt);
        float phase = (t_s / 86400.0f) * LY_TWO_PI;
        float noise = ((float)(rand() % 1000) / 1000.0f - 0.5f) * 1.2f;
        float c = base_c + amp_c * sinf(phase - 2.0f) + noise;
        h->v[i] = (int16_t)lroundf(c * 100.0f);
    }

    h->n = DS_HIST_MAX;
    h->t0 = t0;
    h->dt = dt;
    snprintf(h->series, sizeof(h->series), "%s", series);
    h->window = win_idx;
    h->complete = true;

    data_store_mark_dirty(DS_DIRTY_HISTORY);
}

static const data_store_commands_t s_commands = {
    .fuel_command    = cmd_fuel_command,
    .fuel_request    = cmd_fuel_request,
    .water_fresh_command = cmd_water_fresh_command,
    .water_gray_command  = cmd_water_gray_command,
    .water_request       = cmd_water_request,
    .gyro_reboot     = cmd_gyro_reboot,
    .battery_command = cmd_battery_command,
    .history_request = cmd_history_request,
    .gyro_command    = cmd_gyro_command,
    .wroom_setup     = cmd_wroom_setup,
};

/*----------------------------------------------------------
 * Mock data feeder — sim stand-in for the MQTT producer.
 * Animates plausible values; --static freezes at fixed demo values.
 *--------------------------------------------------------*/

static bool g_static_mode = false;

static void mock_feed_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    static uint32_t n = 0;
    n++;
    if(g_static_mode && n > 1) return;

    dashboard_values_t *v = data_store();
    uint32_t now_ms = tick_cb();

    /* fuel: drains slowly, rises while FILL MODE is on */
    static float fuel = 62.0f;
    if(g_static_mode) fuel = 42.0f;
    else {
        fuel += v->fuel_filling ? 0.6f : -0.015f;
        if(fuel < 4.0f) fuel = 4.0f;
        if(fuel > 100.0f) fuel = 100.0f;
    }
    v->fuel_pct = fuel;

    /* fresh drains, gray fills */
    static float fresh = 68.0f, gray = 31.0f;
    if(g_static_mode) { fresh = 68.0f; gray = 31.0f; }
    else {
        fresh -= 0.01f; if(fresh < 3.0f) fresh = 3.0f;
        gray  += 0.015f; if(gray > 97.0f) gray = 97.0f;
    }
    v->fresh_pct = fresh;
    v->gray_pct  = gray;

    /* temps: mild wander around plausible camper values */
    v->temp_in_f   = g_static_mode ? 71.0f : 71.0f + 2.0f * sinf((float)n * 0.02f);
    v->temp_out_f  = g_static_mode ? 58.0f : 58.0f + 4.0f * sinf((float)n * 0.017f);
    v->temp_batt_f = g_static_mode ? 77.0f : 77.0f + 1.0f * sinf((float)n * 0.01f);

    /* pitch/roll wander +-6 deg; each feed tick counts as one incoming
     * gyro/level message (bumps the seq the LEVEL screen's wake hint
     * watches). Starts ZEROED so the indicator is demoable/screenshot-able;
     * the RESET button (clear_zero) flips it off. */
    v->pitch_deg = g_static_mode ? 2.3f : 6.0f * sinf((float)n * 0.03f);
    v->roll_deg  = g_static_mode ? -1.1f : 5.0f * sinf((float)n * 0.021f + 1.0f);
    v->gyro_level_seq++;
    if(n <= 1) v->gyro_zeroed = true;   /* commands own it after the first tick */

    /* battery: charging */
    static float soc = 54.0f;
    if(g_static_mode) soc = 76.0f;
    else { soc += 0.03f; if(soc > 99.0f) soc = 60.0f; }
    v->battery.soc_pct    = soc;
    v->battery.volts      = g_static_mode ? 13.4f : 12.6f + (soc / 100.0f) * 1.2f;
    v->battery.amps       = g_static_mode ? 8.2f  : 6.0f + 4.0f * sinf((float)n * 0.05f);
    v->battery.watts      = v->battery.volts * v->battery.amps;
    v->battery.temp_t1_f  = g_static_mode ? 81.0f : 81.0f + sinf((float)n * 0.02f) * 2.0f;
    v->battery.temp_t2_f  = g_static_mode ? 82.0f : 82.0f + cosf((float)n * 0.02f) * 2.0f;
    v->battery.temp_mos_f = g_static_mode ? 86.0f : 86.0f + sinf((float)n * 0.03f) * 3.0f;
    v->battery.remain_ah  = g_static_mode ? 142.0f : 100.0f + soc * 0.42f;
    v->battery.full_ah    = 200.0f;
    v->battery.cycles     = 143;
    v->battery.soh_pct    = 97.4f;
    v->battery.chg_en     = true;
    v->battery.dis_en     = true;
    v->battery.balancing  = g_static_mode ? true : (((n / 10) % 3) == 0);
    if(n <= 1) v->battery.ble_up = true; /* command interface flips it false; stays paused after that */
    v->battery.stale      = false;
    v->battery.alarm_count = 0;
    if(!g_static_mode && (n % 137) == 0) {
        v->battery.alarm_count = 1;
        snprintf(v->battery.alarms[0], sizeof(v->battery.alarms[0]), "CELL OVP");
    }

    ds_cells_t *c = &v->cells;
    const int CELLS = 4;                 /* match the real 4S2P pack (8 cells, 4 series groups) */
    c->count = CELLS;
    int base = 3280;
    for(int i = 0; i < CELLS; i++) {
        c->mv[i] = (int16_t)(base + i * 3 + (g_static_mode ? 0 : (int)(5.0f * sinf((float)n * 0.02f + (float)i))));
    }
    int16_t mn = c->mv[0], mx = c->mv[0], mn_i = 0, mx_i = 0;
    for(int i = 1; i < CELLS; i++) {
        if(c->mv[i] < mn) { mn = c->mv[i]; mn_i = i; }
        if(c->mv[i] > mx) { mx = c->mv[i]; mx_i = i; }
    }
    c->min_idx = mn_i;
    c->max_idx = mx_i;
    c->delta_mv = (int16_t)(mx - mn);

    /* system nodes: wifi/mqtt/fuel/gyro/temp/door/power stay up;
     * water flaps offline ~every 20s to demo staleness dimming. */
    v->nodes[DS_NODE_WIFI].online = true;
    v->nodes[DS_NODE_MQTT].online = true;

    bool water_up = g_static_mode ? true : (((n / 100) % 2) == 0);
    static const ds_node_id_t hb_nodes[] = {
        DS_NODE_FUEL, DS_NODE_WATER, DS_NODE_DOOR, DS_NODE_GYRO, DS_NODE_TEMP, DS_NODE_POWER
    };
    for(size_t k = 0; k < sizeof(hb_nodes) / sizeof(hb_nodes[0]); k++) {
        ds_node_id_t id = hb_nodes[k];
        bool online = (id == DS_NODE_WATER) ? water_up : true;
        v->nodes[id].online = online;
        if(online) v->nodes[id].last_seen_ms = now_ms;
        snprintf(v->nodes[id].fw, sizeof(v->nodes[id].fw), "0.4.0");
        v->nodes[id].uptime_s = now_ms / 1000;
        v->nodes[id].rssi = (int16_t)(-48 - (int)(id * 3));
    }

    snprintf(v->self_ip, sizeof(v->self_ip), "192.168.1.42");
    v->self_rssi = -52;
    v->self_uptime_s = now_ms / 1000;

    v->epoch_s = time(NULL);

    data_store_mark_dirty(DS_DIRTY_ALL);
}

/*----------------------------------------------------------
 * Screenshot: LVGL snapshot (ARGB8888) -> 24-bit BMP on disk
 *--------------------------------------------------------*/

static int save_screenshot_bmp(const char *path)
{
    lv_draw_buf_t *snap = lv_snapshot_take(lv_screen_active(),
                                           LV_COLOR_FORMAT_ARGB8888);
    if(snap == NULL) {
        fprintf(stderr, "screenshot: lv_snapshot_take failed\n");
        return -1;
    }

    const int32_t w = snap->header.w;
    const int32_t h = snap->header.h;
    const uint32_t stride = snap->header.stride;
    const uint32_t row_out = (uint32_t)((3 * w + 3) & ~3);
    const uint32_t data_size = row_out * (uint32_t)h;
    const uint32_t file_size = 54 + data_size;

    FILE *f = fopen(path, "wb");
    if(f == NULL) {
        fprintf(stderr, "screenshot: cannot open %s\n", path);
        lv_draw_buf_destroy(snap);
        return -1;
    }

    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    memcpy(&hdr[2],  &file_size, 4);
    uint32_t off = 54;          memcpy(&hdr[10], &off, 4);
    uint32_t info = 40;         memcpy(&hdr[14], &info, 4);
    memcpy(&hdr[18], &w, 4);
    memcpy(&hdr[22], &h, 4);
    uint16_t planes = 1;        memcpy(&hdr[26], &planes, 2);
    uint16_t bpp = 24;          memcpy(&hdr[28], &bpp, 2);
    memcpy(&hdr[34], &data_size, 4);
    fwrite(hdr, 1, sizeof(hdr), f);

    uint8_t *row = malloc(row_out);
    memset(row, 0, row_out);
    for(int32_t y = h - 1; y >= 0; y--) {          /* BMP is bottom-up */
        const uint8_t *src = snap->data + (uint32_t)y * stride;
        for(int32_t x = 0; x < w; x++) {
            row[3 * x + 0] = src[4 * x + 0];       /* B */
            row[3 * x + 1] = src[4 * x + 1];       /* G */
            row[3 * x + 2] = src[4 * x + 2];       /* R */
        }
        fwrite(row, 1, row_out, f);
    }
    free(row);
    fclose(f);
    lv_draw_buf_destroy(snap);
    printf("screenshot written: %s (%dx%d)\n", path, (int)w, (int)h);
    return 0;
}

/*----------------------------------------------------------
 * main
 *--------------------------------------------------------*/

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s [--size small|large] [--screenshot out.bmp] [--run-for MS]\n"
        "          [--static] [--screen main|level|fuel|water|battery|system|fresh|gray|history|modebar]\n",
        argv0);
}

int main(int argc, char **argv)
{
    ui_size_t size = UI_SIZE_SMALL;
    const char *screenshot_path = NULL;
    const char *screen_name = NULL;
    long run_for_ms = -1;

    for(int i = 1; i < argc; i++) {
        if(strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            i++;
            if(strcmp(argv[i], "small") == 0)      size = UI_SIZE_SMALL;
            else if(strcmp(argv[i], "large") == 0) size = UI_SIZE_LARGE;
            else { usage(argv[0]); return 2; }
        }
        else if(strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshot_path = argv[++i];
        }
        else if(strcmp(argv[i], "--run-for") == 0 && i + 1 < argc) {
            run_for_ms = strtol(argv[++i], NULL, 10);
        }
        else if(strcmp(argv[i], "--static") == 0) {
            g_static_mode = true;
        }
        else if(strcmp(argv[i], "--screen") == 0 && i + 1 < argc) {
            screen_name = argv[++i];
        }
        else {
            usage(argv[0]);
            return 2;
        }
    }

    ui_scale_select(size);
    const ui_scale_t *sc = ui_scale();

    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t *disp = lv_sdl_window_create(sc->hor_res, sc->ver_res);
    lv_sdl_window_set_title(disp, "LandYacht Dashboard (sim)");
    lv_sdl_mouse_create();

    data_store_init();
    data_store_set_commands(&s_commands);

    ui_nav_init();
    ui_sleep_init(sim_backlight);   /* sleep/shield/[zz] logic runs in sim too */

    if(screen_name) {
        ui_screen_id_t id;
        if(strcmp(screen_name, "calibrate") == 0) {
            /* sim-only screenshot hook: the static harness can't tap the
             * CALIBRATE button, so open LEVEL + its modal directly. */
            ui_nav_go(UI_SCREEN_LEVEL);
            ui_level_show_calibrate();
        }
        else if(ui_nav_parse_name(screen_name, &id)) ui_nav_go(id);
        else { usage(argv[0]); return 2; }
    }

    lv_timer_create(mock_feed_cb, 200, NULL);
    mock_feed_cb(NULL);

    printf("sim: %s (%dx%d)%s\n", sc->name, (int)sc->hor_res, (int)sc->ver_res,
          g_static_mode ? " [static]" : "");

    const uint32_t start = tick_cb();
    while(1) {
        uint32_t wait = lv_timer_handler();
        if(wait > 10) wait = 10;

        uint32_t elapsed = tick_cb() - start;

        /* let every screen's refresh timer (slowest: LEVEL at 500ms)
         * fire at least once before snapshotting */
        if(screenshot_path && elapsed > 700) {
            int rc = save_screenshot_bmp(screenshot_path);
            return rc == 0 ? 0 : 1;
        }
        if(run_for_ms >= 0 && elapsed >= (uint32_t)run_for_ms) {
            printf("sim: clean exit after %ld ms\n", run_for_ms);
            return 0;
        }

        usleep(wait * 1000);
    }
}
