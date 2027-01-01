#pragma once
#define WL_CONNECTED 3
struct SimWiFi {
    int status() const { return WL_CONNECTED; }
    int RSSI() const { return -58; }
};
extern SimWiFi WiFi;
