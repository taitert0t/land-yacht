/**
 * main_cyd.cpp — ESP32 CYD device port (env:cyd only; excluded from
 * env:sim by build_src_filter).
 *
 * Drives the real "Cheap Yellow Display" (ESP32-2432S028:
 * ESP32 + ILI9341 320x240 SPI + XPT2046 touch) with the shared LVGL
 * screens under src/ui/, fed live from MQTT via LandYachtNet.
 *
 * Responsibilities (device analogue of main_sim.c):
 *   1. Bring up ILI9341 over TFT_eSPI + backlight, register an LVGL
 *      partial-buffer display with a flush callback.
 *   2. Bring up XPT2046 touch on its own HSPI bus, register an LVGL
 *      pointer indev.
 *   3. ui_scale_select(UI_SIZE_SMALL); data_store_init(); ui_nav_init().
 *   4. Feed data_store() from MQTT callbacks (PubSubClient/ArduinoJson),
 *      calling data_store_mark_dirty() per topic — mirroring the legacy
 *      modules/cyd-dashboard mapping plus the JK BMS topics.
 *   5. Wire the data_store command interface to MQTT publishes.
 *   6. lv_timer_handler() + net.loop() from loop().
 *
 * src/ui/ and src/data/ compile for this target as-is — no SDL, no
 * Arduino includes live there. This file is the ONLY Arduino/MQTT unit.
 */

#ifdef ARDUINO

#include <Arduino.h>
#include <SPI.h>
#include <time.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <ArduinoJson.h>

#include "lvgl.h"

#include "LandYachtNet.h"

extern "C" {
#include "ui/ui_scale.h"
#include "ui/ui_nav.h"
#include "ui/ui_sleep.h"
#include "data/data_store.h"
}

/*----------------------------------------------------------
 * Hardware pins / constants
 *--------------------------------------------------------*/

#define SCREEN_W   320
#define SCREEN_H   240
#define PIN_BL     21          /* backlight, active-HIGH, analogWrite */

/* XPT2046 touch is on a SEPARATE HSPI bus from the display SPI. */
#define TOUCH_CLK  25
#define TOUCH_MISO 39
#define TOUCH_MOSI 32
#define TOUCH_CS   33
#define TOUCH_IRQ  36

/* Default raw->pixel calibration (no cal screen this build).
 * TODO: touch calibration screen + NVS persistence. */
static const int TOUCH_X_MIN = 340;
static const int TOUCH_X_MAX = 3860;
static const int TOUCH_Y_MIN = 260;
static const int TOUCH_Y_MAX = 3840;

/*----------------------------------------------------------
 * Globals
 *--------------------------------------------------------*/

static TFT_eSPI            tft;
static SPIClass            touchSPI(HSPI);
static XPT2046_Touchscreen touch(TOUCH_CS, TOUCH_IRQ);

/* Partial LVGL draw buffer — 40 rows, RGB565 (~25KB). Heap-allocated
 * in setup() BEFORE WiFi/MQTT come up: the heap is still unfragmented
 * then, so this large block lands cleanly. A late alloc (after WiFi)
 * would risk failing. Full-screen would not fit; partial only. */
#define DRAW_BUF_LINES 40
#define DRAW_BUF_BYTES (SCREEN_W * DRAW_BUF_LINES * 2)
static uint8_t *s_draw_buf = nullptr;

static LandYachtNet net("cyd", "1.3.0");   /* 1.3.0: calibration dialog (axis-aware zeroing) */

/* Clock timezone (bench default). LY_TZ_OFFSET_SEC = base UTC offset in
 * seconds (e.g. US Pacific = -8*3600); LY_TZ_DST_SEC = extra DST seconds
 * (3600 to apply DST, else 0). A van travels, so TODO: make this settable. */
/* US Pacific: base UTC-8, +1h DST -> PST in winter, PDT in summer.
 * TODO: make settable from the UI (owner wants to tap the clock to change it). */
#ifndef LY_TZ_OFFSET_SEC
#define LY_TZ_OFFSET_SEC (-8 * 3600)
#endif
#ifndef LY_TZ_DST_SEC
#define LY_TZ_DST_SEC 3600
#endif

static bool s_time_synced = false;
static bool s_ntp_kicked  = false;

/*----------------------------------------------------------
 * LVGL display flush — push a rendered partial area to the panel
 *--------------------------------------------------------*/

static void disp_flush_cb(lv_display_t *disp, const lv_area_t *area,
                          uint8_t *px_map)
{
    uint32_t w = (uint32_t)(area->x2 - area->x1 + 1);
    uint32_t h = (uint32_t)(area->y2 - area->y1 + 1);

    tft.startWrite();
    tft.setAddrWindow(area->x1, area->y1, w, h);
    /* swap=true: LVGL renders native-endian RGB565, panel wants BE. */
    tft.pushColors((uint16_t *)px_map, w * h, true);
    tft.endWrite();

    lv_display_flush_ready(disp);
}

/*----------------------------------------------------------
 * LVGL pointer indev — XPT2046 raw -> pixel
 *--------------------------------------------------------*/

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    LV_UNUSED(indev);

    static bool s_touch_down = false;
    if(!touch.tirqTouched() || !touch.touched()) {
        data->state = LV_INDEV_STATE_RELEASED;
        s_touch_down = false;
        return;
    }

    TS_Point p = touch.getPoint();

    long x = map(p.x, TOUCH_X_MIN, TOUCH_X_MAX, 0, SCREEN_W - 1);
    long y = map(p.y, TOUCH_Y_MIN, TOUCH_Y_MAX, 0, SCREEN_H - 1);
    if(x < 0) x = 0; if(x > SCREEN_W - 1) x = SCREEN_W - 1;
    if(y < 0) y = 0; if(y > SCREEN_H - 1) y = SCREEN_H - 1;

    /* DIAG (temporary): publish each tap edge — raw XPT2046 + mapped pixel — so
     * touch calibration can be checked against where the tap should have landed. */
    if(!s_touch_down && net.mqttConnected()) {
        char tb[72];
        snprintf(tb, sizeof(tb), "{\"raw\":[%d,%d],\"px\":[%ld,%ld]}",
                 (int)p.x, (int)p.y, x, y);
        net.mqtt().publish("landyacht/dash/touch", tb);
    }
    s_touch_down = true;

    data->point.x = (lv_coord_t)x;
    data->point.y = (lv_coord_t)y;
    data->state   = LV_INDEV_STATE_PRESSED;
}

/*----------------------------------------------------------
 * Backlight — the device side of ui_sleep's bl callback
 *--------------------------------------------------------*/

static void cyd_backlight(uint8_t level)
{
    analogWrite(PIN_BL, level);   /* active-HIGH PWM, legacy setBacklight() */
}

/*----------------------------------------------------------
 * data_store command-out interface — MQTT publishes
 *--------------------------------------------------------*/

static void cmd_fuel_command(const char *arg)
{
    char payload[48];
    snprintf(payload, sizeof(payload), "{\"cmd\":\"%s\"}", arg);
    net.mqtt().publish("landyacht/fuel/command", payload);
}

static void cmd_fuel_request(void)
{
    net.mqtt().publish("landyacht/fuel/request", "{}");
}

static void cmd_water_fresh_command(const char *arg)
{
    char payload[48];
    snprintf(payload, sizeof(payload), "{\"cmd\":\"%s\"}", arg);
    net.mqtt().publish("landyacht/water/fresh/command", payload);
}

static void cmd_water_gray_command(const char *arg)
{
    char payload[48];
    snprintf(payload, sizeof(payload), "{\"cmd\":\"%s\"}", arg);
    net.mqtt().publish("landyacht/water/gray/command", payload);
}

static void cmd_water_request(void)
{
    net.mqtt().publish("landyacht/water/request", "{}");
}

static void cmd_gyro_reboot(void)
{
    net.mqtt().publish("landyacht/gyro/command", "{\"cmd\":\"reboot\"}");
}

/* Gyro topic contract (leveling-gyro build): set_zero / clear_zero /
 * active / idle as {"cmd":X}; set_zero optionally carries an axis
 * ("lr"/"fb"/"both"). NULL axis omits the field — gyro fw 0.3.2 treats
 * absent as "both", so this ships safely before/after the node. */
static void cmd_gyro_command(const char *arg, const char *axis)
{
    char payload[64];
    if(axis)
        snprintf(payload, sizeof(payload), "{\"cmd\":\"%s\",\"axis\":\"%s\"}", arg, axis);
    else
        snprintf(payload, sizeof(payload), "{\"cmd\":\"%s\"}", arg);
    net.mqtt().publish("landyacht/gyro/command", payload);
}

static void cmd_wroom_setup(void)
{
    net.mqtt().publish("landyacht/wroom/command", "{\"cmd\":\"setup\"}");
}

static void cmd_battery_command(const char *arg)
{
    /* bms-node expects a plain-text payload (ble_pause / ble_resume). */
    net.mqtt().publish("landyacht/battery/command", arg);
}

/*----------------------------------------------------------
 * TEMP HISTORY — logging-design.md §6 query/reply protocol.
 *
 * Request: {"req":N,"series":"...","window":"24h|7d|30d","points":300}
 * on landyacht/history/request. Reply chunks land on
 * landyacht/history/reply/<req> (subscribed as a single-level wildcard,
 * .../reply/+): {"req":N,"s":i,"tot":T,"t0":epoch,"dt":sec,"unit":"c",
 * "v":[int16 centi-units...]}. Because the CYD always requests the
 * documented default of 300 points, the per-chunk stride is derivable
 * from "tot" alone (ceil(300/tot)) the moment ANY chunk arrives — no
 * need to see chunk s=0 first, so out-of-order (but not lost) chunks
 * still land in the right slot.
 *--------------------------------------------------------*/

static uint16_t s_hist_req_id    = 0;
static uint8_t  s_hist_tot       = 0;      /* 0 = not yet known for this request */
static uint16_t s_hist_stride    = 0;      /* values per chunk, derived from tot */
static uint32_t s_hist_recv_bits = 0;      /* bitmap of chunk indices received */
static uint32_t s_hist_req_ms    = 0;      /* millis() the current request went out */
static bool     s_hist_retried   = false;  /* re-request already fired for this req? */

static uint8_t window_str_to_idx(const char *w)
{
    if(strcmp(w, "7d")  == 0) return 1;
    if(strcmp(w, "30d") == 0) return 2;
    return 0;
}

static const char *window_idx_to_str(uint8_t idx)
{
    if(idx == 1) return "7d";
    if(idx == 2) return "30d";
    return "24h";
}

/* Publishes the request and resets chunk-reassembly state. is_retry keeps
 * the store's existing series/window/buffer (a ~2s-timeout re-request of
 * the SAME series, logging-design.md §6 loss handling); a fresh
 * UI-driven request clears the buffer and flips the store into "loading"
 * so ui_history.c shows "waiting for data..." instead of a stale graph. */
static void send_history_request(const char *series, const char *window, bool is_retry)
{
    dashboard_values_t *v = data_store();
    ds_history_t *h = &v->history;

    s_hist_req_id++;
    s_hist_tot       = 0;
    s_hist_stride    = 0;
    s_hist_recv_bits = 0;
    s_hist_req_ms    = millis();
    s_hist_retried   = is_retry;   /* the retry itself must not re-retry */

    if(!is_retry) {
        snprintf(h->series, sizeof(h->series), "%s", series);
        h->window   = window_str_to_idx(window);
        h->n        = 0;
        h->complete = false;
    }

    char payload[96];
    snprintf(payload, sizeof(payload),
             "{\"req\":%u,\"series\":\"%s\",\"window\":\"%s\",\"points\":%d}",
             (unsigned)s_hist_req_id, series, window, DS_HIST_MAX);
    net.mqtt().publish("landyacht/history/request", payload);
}

static void cmd_history_request(const char *series, const char *window)
{
    send_history_request(series, window, false);
}

static const data_store_commands_t s_commands = {
    cmd_fuel_command,
    cmd_fuel_request,
    cmd_water_fresh_command,
    cmd_water_gray_command,
    cmd_water_request,
    cmd_gyro_reboot,
    cmd_battery_command,
    cmd_history_request,
    cmd_gyro_command,
    cmd_wroom_setup,
};

/*----------------------------------------------------------
 * MQTT — subscribe on (re)connect, parse on message
 *--------------------------------------------------------*/

static inline float c_to_f(float c)
{
    return (c > -999.0f) ? (c * 9.0f / 5.0f + 32.0f) : -999.0f;
}

static void onMqttConnect(PubSubClient &m)
{
    m.subscribe("landyacht/fuel/level");
    m.subscribe("landyacht/water/fresh");
    m.subscribe("landyacht/water/gray");
    m.subscribe("landyacht/temp/inside");
    m.subscribe("landyacht/temp/outside");
    m.subscribe("landyacht/temp/battery");
    m.subscribe("landyacht/gyro/level");
    m.subscribe("landyacht/system/heartbeat");
    m.subscribe("landyacht/battery/bms");
    m.subscribe("landyacht/battery/bms/cells");
    m.subscribe("landyacht/battery/bms/info");
    m.subscribe("landyacht/history/reply/+");   /* logging-design.md §6 */
}

static const char HIST_REPLY_PREFIX[] = "landyacht/history/reply/";

static void onMqttMessage(char *topic, byte *payload, unsigned int length)
{
    dashboard_values_t *v   = data_store();
    uint32_t            now = millis();

    /* TEMP HISTORY reply chunk (logging-design.md §6): handled up front with
     * its own larger, short-lived document — a ~80-value int16 array chunk
     * plus ArduinoJson's per-element overhead doesn't reliably fit the 512B
     * doc every other topic below uses. */
    if(strncmp(topic, HIST_REPLY_PREFIX, sizeof(HIST_REPLY_PREFIX) - 1) == 0) {
        StaticJsonDocument<1536> hdoc;
        if(deserializeJson(hdoc, payload, length)) return;

        uint16_t req = hdoc["req"] | 0;
        if(req != s_hist_req_id) return;              /* stale reply, ignore */

        uint8_t s   = hdoc["s"]   | 0;
        uint8_t tot = hdoc["tot"] | 0;
        if(tot == 0 || tot > 32 || s >= tot) return;

        if(s_hist_tot == 0) {
            s_hist_tot    = tot;
            s_hist_stride = (uint16_t)((DS_HIST_MAX + tot - 1) / tot);
        }
        else if(tot != s_hist_tot) {
            return;                                    /* inconsistent reply, drop */
        }

        ds_history_t *h = &v->history;
        h->t0 = hdoc["t0"] | h->t0;
        h->dt = hdoc["dt"] | h->dt;

        uint32_t offset = (uint32_t)s * s_hist_stride;
        JsonArray varr = hdoc["v"].as<JsonArray>();
        uint32_t i = 0;
        for(JsonVariant e : varr) {
            if(offset + i >= DS_HIST_MAX) break;
            h->v[offset + i] = (int16_t)(e.as<int>());
            i++;
        }

        s_hist_recv_bits |= (1UL << s);
        uint32_t all_bits = (tot >= 32) ? 0xFFFFFFFFUL : ((1UL << tot) - 1UL);
        if((s_hist_recv_bits & all_bits) == all_bits) {
            h->n        = DS_HIST_MAX;
            h->complete = true;
        }
        data_store_mark_dirty(DS_DIRTY_HISTORY);
        return;
    }

    /* bms cells payload can exceed 256; give it headroom. */
    StaticJsonDocument<512> doc;
    if(deserializeJson(doc, payload, length)) return;

    if(strcmp(topic, "landyacht/fuel/level") == 0) {
        v->fuel_pct = doc["pct"] | -1.0f;
        const char *mode = doc["mode"] | "standby";
        v->fuel_filling = (strcmp(mode, "filling") == 0);
        v->nodes[DS_NODE_FUEL].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_FUEL | DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/water/fresh") == 0) {
        v->fresh_pct = doc["pct"] | -1.0f;
        v->nodes[DS_NODE_WATER].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_WATER | DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/water/gray") == 0) {
        v->gray_pct = doc["pct"] | -1.0f;
        v->nodes[DS_NODE_WATER].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_WATER | DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/temp/inside") == 0) {
        v->temp_in_f = c_to_f(doc["avg_c"] | -999.0f);
        v->nodes[DS_NODE_TEMP].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_TEMP | DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/temp/outside") == 0) {
        v->temp_out_f = c_to_f(doc["c"] | -999.0f);
        v->nodes[DS_NODE_TEMP].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_TEMP | DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/temp/battery") == 0) {
        v->temp_batt_f = c_to_f(doc["c"] | -999.0f);
        data_store_mark_dirty(DS_DIRTY_TEMP);
    }
    else if(strcmp(topic, "landyacht/gyro/level") == 0) {
        v->pitch_deg = doc["pitch"] | 0.0f;
        v->roll_deg  = doc["roll"]  | 0.0f;
        v->gyro_zeroed = doc["zeroed"] | false;   /* topic contract (leveling-gyro) */
        v->gyro_level_seq++;                       /* LEVEL screen's wake hint watches this */
        v->nodes[DS_NODE_GYRO].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_LEVEL | DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/system/heartbeat") == 0) {
        const char *node = doc["node"] | "";
        if      (strcmp(node, "fuel")  == 0) v->nodes[DS_NODE_FUEL].last_seen_ms  = now;
        else if (strcmp(node, "water") == 0) v->nodes[DS_NODE_WATER].last_seen_ms = now;
        else if (strcmp(node, "gyro")  == 0) v->nodes[DS_NODE_GYRO].last_seen_ms  = now;
        else if (strcmp(node, "temp")  == 0) v->nodes[DS_NODE_TEMP].last_seen_ms  = now;
        else if (strcmp(node, "door")  == 0) v->nodes[DS_NODE_DOOR].last_seen_ms  = now;
        else if (strcmp(node, "power") == 0) v->nodes[DS_NODE_POWER].last_seen_ms = now;
        data_store_mark_dirty(DS_DIRTY_NODES);
    }
    else if(strcmp(topic, "landyacht/battery/bms") == 0) {
        ds_battery_t *b = &v->battery;
        bool proto_ok = doc["proto_ok"] | false;
        if(proto_ok) {
            b->soc_pct    = doc["soc"]       | -1.0f;
            b->volts      = doc["volts"]     | 0.0f;
            b->amps       = doc["amps"]      | 0.0f;
            b->watts      = doc["watts"]     | 0.0f;
            b->temp_t1_f  = c_to_f(doc["temp_t1"]  | -999.0f);
            b->temp_t2_f  = c_to_f(doc["temp_t2"]  | -999.0f);
            b->temp_mos_f = c_to_f(doc["temp_mos"] | -999.0f);
            b->remain_ah  = doc["remain_ah"] | 0.0f;
            b->full_ah    = doc["full_ah"]   | 0.0f;
            b->cycles     = doc["cycles"]    | 0;
            b->soh_pct    = doc["soh"]       | 0.0f;
            b->chg_en     = doc["chg_en"]    | false;
            b->dis_en     = doc["dis_en"]    | false;
            b->balancing  = doc["balancing"] | false;

            int count = 0;
            JsonArray alarms = doc["alarms"].as<JsonArray>();
            for(JsonVariant a : alarms) {
                if(count >= DS_MAX_ALARMS) break;
                snprintf(b->alarms[count], sizeof(b->alarms[count]), "%s",
                         a.as<const char *>());
                count++;
            }
            b->alarm_count = count;
        }
        const char *ble = doc["ble"] | "down";
        b->ble_up = (strcmp(ble, "up") == 0);
        b->stale  = doc["stale"] | false;
        data_store_mark_dirty(DS_DIRTY_BATTERY);
    }
    else if(strcmp(topic, "landyacht/battery/bms/cells") == 0) {
        ds_cells_t *c = &v->cells;
        JsonArray mv = doc["mv"].as<JsonArray>();
        int i = 0;
        for(JsonVariant e : mv) {
            if(i >= 8) break;
            c->mv[i++] = (int16_t)(e.as<int>());
        }
        c->count = i;   /* real series-group count (this pack is 4S -> 4) */
        c->delta_mv = (int16_t)(doc["delta_mv"] | 0);
        c->min_idx  = doc["min"] | 0;
        c->max_idx  = doc["max"] | 0;
        data_store_mark_dirty(DS_DIRTY_CELLS);
    }
    else if(strcmp(topic, "landyacht/battery/bms/info") == 0) {
        /* vendor/hw/sw are retained info; not surfaced in a ds field
         * yet — accepted so the subscription is exercised. */
    }
}

/*----------------------------------------------------------
 * setup / loop
 *--------------------------------------------------------*/

void setup()
{
    Serial.begin(115200);
    Serial.println("cyd-dashboard-lvgl: device port booting");

    /* --- Display --- */
    tft.init();
    tft.setRotation(1);           /* landscape 320x240 */
    tft.invertDisplay(true);   /* this CYD batch inverts; true = correct colors + dark bg */
    tft.fillScreen(TFT_BLACK);
    analogWrite(PIN_BL, 255);     /* backlight ON (active-HIGH) */

    /* --- Touch on its own HSPI bus --- */
    touchSPI.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
    touch.begin(touchSPI);
    touch.setRotation(1);

    /* --- LVGL core + partial draw buffer (BEFORE WiFi) --- */
    lv_init();
    lv_tick_set_cb((lv_tick_get_cb_t)millis);

    s_draw_buf = (uint8_t *)malloc(DRAW_BUF_BYTES);   /* before WiFi */

    lv_display_t *disp = lv_display_create(SCREEN_W, SCREEN_H);
    lv_display_set_flush_cb(disp, disp_flush_cb);
    lv_display_set_buffers(disp, s_draw_buf, NULL, DRAW_BUF_BYTES,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);

    /* --- UI + data store (exactly as main_sim.c brings the UI up) --- */
    ui_scale_select(UI_SIZE_SMALL);
    data_store_init();
    data_store_set_commands(&s_commands);
    ui_nav_init();
    /* Screen sleep (legacy tickBacklight port): 60s dim / 120s off /
     * [zz] instant. Touch-only idle via LVGL inactive time — MQTT
     * redraws don't keep the panel lit. */
    ui_sleep_init(cyd_backlight);

    /* --- Network (fragments the heap; buffers are already reserved) --- */
    net.setCallback(onMqttMessage);
    net.onConnect(onMqttConnect);
    net.begin();
    /* logging-design.md §6: bump the CYD's MQTT buffer 512 -> 1024 so a
     * ~80-value TEMP HISTORY chunk (~500B JSON) fits with room to spare.
     * Scoped to THIS node only — called after net.begin() (which sets the
     * shared LandYachtNet default of 512) rather than editing the shared
     * lib, so every other node's RAM budget is untouched. Not bumped
     * further (e.g. to 4KB): the CYD's heap is the tight resource here
     * (DECISIONS.md §4 OOM law), and 1KB is the documented safe bump. */
    net.mqtt().setBufferSize(1024);

    /* NTP is started from loop() once WiFi is actually up — the connect is
     * async, so starting SNTP here in setup() was too early to ever resolve. */

    Serial.printf("cyd-dashboard-lvgl: setup complete, free heap: %u\n",
                  ESP.getFreeHeap());
}

void loop()
{
    net.loop();

    /* Capture 'now' AFTER net.loop(): MQTT callbacks stamp node last_seen_ms
     * with millis() DURING net.loop(), so a 'now' taken before would be < a
     * just-updated last_seen, and the unsigned (now - last_seen) age would
     * underflow to ~4.29e9 -> node flips to "offline". That was the gyro
     * flicker (it publishes ~8x/sec, so it hit nearly every loop). */
    uint32_t now = millis();

    /* WiFi/MQTT node rows track the live link state; heartbeat-fed nodes
     * derive freshness from the 90s last_seen window. */
    dashboard_values_t *v = data_store();
    v->nodes[DS_NODE_WIFI].online = net.wifiConnected();
    v->nodes[DS_NODE_MQTT].online = net.mqttConnected();
    for(int id = DS_NODE_FUEL; id < DS_NODE_COUNT; id++) {
        uint32_t ls = v->nodes[id].last_seen_ms;
        /* Gyro tolerates a long gap — brief weak-signal drops now, and it'll
         * deep-sleep between leveling sessions later — so 10 min keeps it green
         * (stops the flicker). Others use the standard 90s freshness window. */
        uint32_t win = (id == DS_NODE_GYRO) ? 600000UL : 90000UL;
        v->nodes[id].online = (ls != 0) && ((now - ls) < win);
    }
    data_store_mark_dirty(DS_DIRTY_NODES);

    /* TEMP HISTORY: loss handling per logging-design.md §6 — if the current
     * request hasn't fully arrived (all chunk bits set) within ~2s, re-request
     * the whole series ONCE. QoS 0 means silent drops are the failure mode,
     * not reordering (TCP preserves order within the one MQTT connection). */
    if(s_hist_req_ms != 0 && !v->history.complete && !s_hist_retried &&
       (now - s_hist_req_ms) > 2000) {
        send_history_request(v->history.series, window_idx_to_str(v->history.window), true);
    }

    /* DIAG (temporary): publish only when the gyro's online flag flips, so a
     * flicker shows up as rapid on/off messages with the last_seen age. */
    static int s_lastGyroOn = -1;
    int gon = v->nodes[DS_NODE_GYRO].online ? 1 : 0;
    if(gon != s_lastGyroOn && net.mqttConnected()) {
        s_lastGyroOn = gon;
        char gb[64];
        snprintf(gb, sizeof(gb), "{\"on\":%d,\"age_ms\":%lu}",
                 gon, (unsigned long)(now - v->nodes[DS_NODE_GYRO].last_seen_ms));
        net.mqtt().publish("landyacht/dash/gyro", gb);
    }

    /* DIAG (temporary): free-heap telemetry so the navigate-to-freeze OOM can
     * be watched live. min = low-water mark since boot. */
    static uint32_t s_lastHeapMs = 0;
    if(now - s_lastHeapMs > 3000 && net.mqttConnected()) {
        s_lastHeapMs = now;
        char hb[56];
        snprintf(hb, sizeof(hb), "{\"free\":%u,\"min\":%u}",
                 ESP.getFreeHeap(), ESP.getMinFreeHeap());
        net.mqtt().publish("landyacht/dash/heap", hb);
    }

    /* Clock: SNTP only works once WiFi is up. Kick it the first time WiFi
     * connects, then poll for the sync (year>=2020) and publish the epoch. */
    if(!s_time_synced && net.wifiConnected()) {
        if(!s_ntp_kicked) {
            configTime(LY_TZ_OFFSET_SEC, LY_TZ_DST_SEC,
                       "pool.ntp.org", "time.google.com", "time.cloudflare.com");
            s_ntp_kicked = true;
        }
        time_t t = time(nullptr);
        struct tm tmv;
        localtime_r(&t, &tmv);
        if(tmv.tm_year + 1900 >= 2020) {
            v->epoch_s = (long)t;
            data_store_mark_dirty(DS_DIRTY_CLOCK);
            s_time_synced = true;
        }
    }

    lv_timer_handler();
    delay(5);
}

#endif /* ARDUINO */
