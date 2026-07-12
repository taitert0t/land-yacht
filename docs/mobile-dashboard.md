# Mobile Dashboard & Remote Access

> **SUPERSEDED:** now a future optional Pro tier — Pi Zero 2W + Tailscale subscribing
> to the brain's broker; see `DECISIONS.md` §8. The core product needs no phone bridge.

## Phase 1 — View Only (Current Goal)

### Architecture
```
MQTT broker → Pi bridge (subscribe only) → WebSocket → Phone browser
```

### Pi Stack
- Node.js or Python web app on Pi
- Subscribes to MQTT, forwards to browser via WebSocket
- Serves mobile-friendly, LandYacht-branded HTML page
- Read-only — no publish path in the code

### "App" Delivery (No App Store)
Two meta tags in HTML make it installable as home screen app on iOS and Android. User visits once, taps "Add to Home Screen," done.

### Remote Access — Tailscale
- Install on Pi and phone
- Pi gets stable Tailscale IP accessible from anywhere
- No port forwarding, no dynamic DNS, no cloud dependency
- Free for personal use
- Documented as setup step, not something you build

### Screens (mirrors CYD)
- TEMP (4 zones)
- TANKS (fresh + grey)
- LEVEL (gyro/bubble visual)
- DOOR (status only — open/closed, no control)

### Liability Boundary
View-only by design and documentation. No vehicle systems controllable. Door servo remains CYD-only — physical presence required.

---

## Phase 2 — Control (Future)

- PIN authentication before any control elements
- Publish path opened on Pi bridge for specific topics only
- Control candidates: water pump relay, lighting, possibly door servo (with confirmation step)
- Liability position changes once auth exists

---

## Phase 3 — Native App (Future)

- React Native or Flutter — one codebase, iOS + Android
- User enters Tailscale IP in settings
- Full branded LandYacht experience
- App store submission at this stage
  - Apple: $99/year
  - Google Play: $25 one-off

---

## Key Design Principle
Design the MQTT topic structure once, correctly, now. View-only dashboard and future app build on the same foundation — no restructuring needed between phases.
