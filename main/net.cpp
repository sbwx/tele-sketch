#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "net.hpp"

#define NVS_AREA "tele"

NetSettings settings;

bool wifi_connected = false;
int64_t retry_delay = 1000;   // doubles up to a minute
esp_timer_handle_t retry_timer;

/* Settings */
// NVS first, Kconfig only to fill a blank
void readStr(nvs_handle_t h, const char* key, const char* fallback,
             char* out, size_t len) {
    size_t have = len;
    if (nvs_get_str(h, key, out, &have) == ESP_OK && out[0]) return;
    snprintf(out, len, "%s", fallback);
    nvs_set_str(h, key, out);
}

void settingsLoad() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    nvs_handle_t h;
    if (nvs_open(NVS_AREA, NVS_READWRITE, &h) != ESP_OK) {
        // No store, fall back to whatever was built in
        snprintf(settings.ssid, sizeof(settings.ssid), "%s", CONFIG_TS_WIFI_SSID);
        snprintf(settings.pass, sizeof(settings.pass), "%s", CONFIG_TS_WIFI_PASS);
        snprintf(settings.uri, sizeof(settings.uri), "%s", CONFIG_TS_MQTT_URI);
        snprintf(settings.user, sizeof(settings.user), "%s", CONFIG_TS_MQTT_USER);
        snprintf(settings.mqtt_pass, sizeof(settings.mqtt_pass), "%s", CONFIG_TS_MQTT_PASS);
        snprintf(settings.room, sizeof(settings.room), "%s", CONFIG_TS_ROOM);
        settings.dev = CONFIG_TS_DEV_ID;
        return;
    }

    readStr(h, "ssid", CONFIG_TS_WIFI_SSID, settings.ssid, sizeof(settings.ssid));
    readStr(h, "pass", CONFIG_TS_WIFI_PASS, settings.pass, sizeof(settings.pass));
    readStr(h, "uri",  CONFIG_TS_MQTT_URI,  settings.uri,  sizeof(settings.uri));
    readStr(h, "user", CONFIG_TS_MQTT_USER, settings.user, sizeof(settings.user));
    readStr(h, "mpass", CONFIG_TS_MQTT_PASS, settings.mqtt_pass, sizeof(settings.mqtt_pass));
    readStr(h, "room", CONFIG_TS_ROOM,      settings.room, sizeof(settings.room));

    uint16_t dev = 0;
    if (nvs_get_u16(h, "dev", &dev) != ESP_OK || dev == 0) {
        dev = CONFIG_TS_DEV_ID;
        nvs_set_u16(h, "dev", dev);
    }
    settings.dev = dev;

    nvs_commit(h);
    nvs_close(h);

    printf("Settings: room %s, device %u\n", settings.room, settings.dev);
}

/* WiFi */
void retryNow(void* arg) {
    esp_wifi_connect();
}

void onWifiEvent(void* arg, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
        return;
    }

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_connected = false;
        printf("WiFi dropped, retrying in %lld ms\n", retry_delay);
        esp_timer_start_once(retry_timer, retry_delay * 1000);
        retry_delay *= 2;
        if (retry_delay > 60000) retry_delay = 60000;
        return;
    }

    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        wifi_connected = true;
        retry_delay = 1000;
        printf("WiFi up\n");
    }
}

// Never blocks. The canvas comes up whether or not this ever connects.
void wifiStart() {
    if (!settings.ssid[0]) {
        printf("No SSID set, staying offline\n");
        return;
    }

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&init);

    esp_timer_create_args_t timer_args = {};
    timer_args.callback = retryNow;
    timer_args.name = "wifi_retry";
    esp_timer_create(&timer_args, &retry_timer);

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onWifiEvent, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onWifiEvent, NULL, NULL);

    wifi_config_t cfg = {};
    // cfg is zeroed, so a bounded copy leaves the rest as NULs
    memcpy(cfg.sta.ssid, settings.ssid, strnlen(settings.ssid, sizeof(cfg.sta.ssid)));
    memcpy(cfg.sta.password, settings.pass, strnlen(settings.pass, sizeof(cfg.sta.password)));

    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &cfg);
    esp_wifi_set_ps(WIFI_PS_NONE);   // latency matters more than power here
    esp_wifi_start();
}

bool wifiUp() {
    return wifi_connected;
}

/* Link */
// Two queues so the canvas stays on one thread and needs no locking:
// the draw loop fills outbound, the client task fills inbound.
#include "freertos/queue.h"
#include "mqtt_client.h"
#include "esp_crt_bundle.h"

#define QUEUE_DEPTH 512
#define BATCH_MAX   32

QueueHandle_t outbound;
QueueHandle_t inbound;
esp_mqtt_client_handle_t client;
bool link_connected = false;

char topic_mine[96];
char topic_theirs[96];
char topic_presence[96];

// Dropping the oldest keeps drawing smooth when the link is wedged
bool linkSend(const StrokeEvent& e) {
    if (!outbound) return false;
    if (xQueueSend(outbound, &e, 0) == pdTRUE) return true;

    StrokeEvent spill;
    xQueueReceive(outbound, &spill, 0);
    return xQueueSend(outbound, &e, 0) == pdTRUE;
}

bool linkReceive(StrokeEvent* e) {
    if (!inbound) return false;
    return xQueueReceive(inbound, e, 0) == pdTRUE;
}

bool linkUp() {
    return link_connected;
}

void onMqttEvent(void* arg, esp_event_base_t base, int32_t id, void* data) {
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;

    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        link_connected = true;
        printf("Broker up\n");
        esp_mqtt_client_subscribe(client, topic_theirs, 1);
        esp_mqtt_client_publish(client, topic_presence, "online", 0, 1, 1);
        break;

    case MQTT_EVENT_DISCONNECTED:
        link_connected = false;
        printf("Broker dropped\n");
        break;

    case MQTT_EVENT_DATA: {
        int count = ev->data_len / sizeof(StrokeEvent);
        for (int i = 0; i < count; i++) {
            StrokeEvent e;
            memcpy(&e, ev->data + i * sizeof(StrokeEvent), sizeof(StrokeEvent));
            if (e.dev == settings.dev) continue;   // our own, already drawn
            xQueueSend(inbound, &e, 0);
        }
        break;
    }

    default:
        break;
    }
}

// Batches whatever has piled up, a packet per segment would be all overhead
void linkTask(void* arg) {
    uint8_t batch[BATCH_MAX * sizeof(StrokeEvent)];

    while (1) {
        StrokeEvent e;
        if (xQueueReceive(outbound, &e, pdMS_TO_TICKS(20)) != pdTRUE) continue;

        int count = 0;
        memcpy(batch, &e, sizeof(e));
        count++;

        while (count < BATCH_MAX && xQueueReceive(outbound, &e, 0) == pdTRUE) {
            memcpy(batch + count * sizeof(e), &e, sizeof(e));
            count++;
        }

        if (link_connected) {
            esp_mqtt_client_publish(client, topic_mine, (const char*)batch,
                                    count * sizeof(StrokeEvent), 1, 0);
        }
    }
}

void linkStart() {
    if (!settings.uri[0]) {
        printf("No broker set, drawing locally only\n");
        return;
    }

    snprintf(topic_mine, sizeof(topic_mine), "tele/%s/%u/strokes",
             settings.room, settings.dev);
    snprintf(topic_theirs, sizeof(topic_theirs), "tele/%s/+/strokes", settings.room);
    snprintf(topic_presence, sizeof(topic_presence), "tele/%s/%u/presence",
             settings.room, settings.dev);

    outbound = xQueueCreate(QUEUE_DEPTH, sizeof(StrokeEvent));
    inbound  = xQueueCreate(QUEUE_DEPTH, sizeof(StrokeEvent));
    if (!outbound || !inbound) return;

    esp_mqtt_client_config_t cfg = {};
    cfg.broker.address.uri = settings.uri;
    cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.credentials.username = settings.user;
    cfg.credentials.authentication.password = settings.mqtt_pass;

    // Under Cloudflare's roughly 100s idle cut off
    cfg.session.keepalive = 30;

    // The broker holds our missed strokes while we are off. This and
    // persistence on the broker are a pair, one without the other does nothing.
    cfg.session.disable_clean_session = true;

    cfg.session.last_will.topic = topic_presence;
    cfg.session.last_will.msg = "offline";
    cfg.session.last_will.qos = 1;
    cfg.session.last_will.retain = 1;

    client = esp_mqtt_client_init(&cfg);
    if (!client) return;

    esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, onMqttEvent, NULL);
    esp_mqtt_client_start(client);

    xTaskCreate(linkTask, "link", 4096, NULL, 4, NULL);
}
