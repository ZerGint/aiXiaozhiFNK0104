// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "gamepad_manager.h"
#include <esp_log.h>

#define TAG "GamepadManager"

void GamepadManager::StartScanAndConnect() {
    ESP_LOGI(TAG, "Starting Bluetooth LE scan for Xbox Controller...");
    // Future BLE HID Host implementation
}

void GamepadManager::StopScan() {
    ESP_LOGI(TAG, "Stopping Bluetooth LE scan.");
}
