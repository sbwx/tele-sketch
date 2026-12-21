#pragma once

#include <stdint.h>

/* Settings. NVS, seeded from Kconfig on first boot. */
struct NetSettings {
    char ssid[33];
    char pass[65];
    char uri[128];
    char user[33];
    char mqtt_pass[65];
    char room[33];
    uint16_t dev;
};

extern NetSettings settings;

void settingsLoad();
void wifiStart();
bool wifiUp();

/* Link. Nothing here blocks the draw loop. */
#include "strokes.hpp"

void linkStart();
bool linkSend(const StrokeEvent& e);
bool linkReceive(StrokeEvent* e);
bool linkUp();
