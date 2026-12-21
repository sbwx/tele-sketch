#pragma once

#include <stdint.h>

/* Settings live in NVS, seeded from Kconfig the first time the board boots */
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

/* The link. Nothing here ever blocks the draw loop. */
#include "strokes.hpp"

void linkStart();
bool linkSend(const StrokeEvent& e);
bool linkReceive(StrokeEvent* e);
bool linkUp();
