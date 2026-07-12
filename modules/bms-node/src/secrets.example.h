#pragma once
// ============================================================
//  LandYacht — BMS Node credentials TEMPLATE
//  Copy this file to secrets.h (same folder) and fill in real
//  values. secrets.h is gitignored and must NEVER be committed.
//
//  WiFi/MQTT credentials come from the shared LandYachtNet
//  secrets.h (shared/LandYachtNet/src/secrets.h) — this file is
//  ONLY for BMS-specific BLE identification.
// ============================================================

// Exact BLE MAC address of the JK BMS, e.g. "AA:BB:CC:DD:EE:FF".
// Leave empty ("") to scan by advertised-name prefix instead
// (recommended until you've confirmed the BMS's real address).
#define LY_BMS_BLE_ADDR ""

// Used only when LY_BMS_BLE_ADDR is empty — matches the start of
// the BMS's advertised BLE name. JK BMS units advertise names like
// "JK-B2A8S20P" or "JK_BD4A20S4P" — all start with "JK".
#define LY_BMS_NAME_PREFIX "JK"
