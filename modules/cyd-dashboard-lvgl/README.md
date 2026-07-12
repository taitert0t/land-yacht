# cyd-dashboard-lvgl

LVGL 9 rewrite of the LandYacht CYD dashboard. Screens are developed and
verified **natively on the Mac** in an SDL2 window (`env:sim`), then ported to
the ESP32 CYD (`env:cyd`) with no changes to the UI code.

## Prerequisites (sim)

```sh
brew install sdl2      # Homebrew ships sdl2-compat; works as-is
```

## Build & run

```sh
pio run -e sim                                   # build
./.pio/build/sim/program --size small            # 320x240 (CYD)
./.pio/build/sim/program --size large            # 800x480 (future S3 panel)
```

Flags:

| Flag | Meaning |
|---|---|
| `--size small\|large` | pick the screen-size table entry (default `small`) |
| `--screenshot out.bmp` | render one frame, save 24-bit BMP, exit |
| `--run-for MS` | exit cleanly after MS milliseconds (smoke tests) |

`pio run -e cyd` is the **full device target** — deployed and live on the CYD
hardware (fw 1.3.0): display + XPT2046 touch + LandYachtNet MQTT glue all real.
`src/main_cyd.cpp` is the device entry. OTA via `pio run -e cyd_ota -t upload`
(auth from the `LY_OTA_PASS` env var).

## Layout

```
include/lv_conf.h      LVGL config (16-bit color, montserrat 14/20/28/48)
src/main_sim.c         sim entry: SDL window, arg parsing, mock data feeder
src/main_cyd.cpp       device entry (live: display/touch/MQTT glue)
src/ui/                SCREENS GO HERE — platform-agnostic, LVGL only.
                       No SDL, no Arduino, no MQTT includes.
  ui_scale.h/.c        screen-size table (small/large). ALL layout metrics
                       (grid cells, paddings, radii, font tiers) come from
                       ui_scale() — never hardcode pixels in screens.
  ui_home.h/.c         placeholder home screen: title bar + 2x3 tile grid,
                       the reference pattern for new screens
src/data/data_store.*  single source of truth for dashboard values.
                       Plain C struct + dirty-flag bitmask. Producers write
                       and mark dirty; screens poll data_store_take_dirty()
                       and repaint only what changed.
                       sim producer: mock timer in main_sim.c
                       device producer: MQTT callbacks (later phase)
```

## Adding a screen (next agent)

1. Create `src/ui/ui_<name>.h/.c` following `ui_home.c`.
2. Pull every metric from `ui_scale()`; add fields to the table if needed
   (both entries!) rather than hardcoding.
3. Bind values via `data_store()` + dirty flags; add bits/fields in
   `src/data/data_store.h` as new telemetry arrives.
4. Verify at both sizes:
   `./.pio/build/sim/program --size small --screenshot small.bmp` (and `large`).
