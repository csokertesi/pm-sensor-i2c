#include <Arduino.h>
#include <HTTPClient.h>
#include <SensirionI2CSen5x.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_sleep.h>

#include "wifi_credentials.h"

namespace {

constexpr uint32_t kFanSpinupMs = 30 * 1000;
constexpr uint32_t kWifiConnectTimeoutMs = 15 * 1000;
constexpr uint64_t kDeepSleepDurationUs = 15ULL * 60ULL * 1000000ULL;
constexpr char kMeasurementKey[] = "sen1";
constexpr char kMeasurementEndpoint[] = "http://localhost/measurement";

SensirionI2CSen5x sen5x;

struct MeasurementData {
    float pm1p0 = NAN;
    float pm2p5 = NAN;
    float pm4p0 = NAN;
    float pm10p0 = NAN;
    float humidity = NAN;
    float temperature = NAN;
    float vocIndex = NAN;
    float noxIndex = NAN;
};

MeasurementData lastMeasurement;

void dieAndSleep() {
    Serial.println("Entering deep sleep (safe path).");
    esp_sleep_enable_timer_wakeup(kDeepSleepDurationUs);
    esp_deep_sleep_start();
}

bool initSensor() {
    sen5x.begin(Wire);
    int16_t error = sen5x.deviceReset();
    if (error) {
        Serial.printf("SEN5x reset failed: %d\n", error);
        return false;
    }
    delay(100);
    return true;
}

bool performMeasurement() {
    int16_t error = sen5x.startMeasurement();
    if (error) {
        Serial.printf("SEN5x startMeasurement failed: %d\n", error);
        return false;
    }

    Serial.println("Spinning up fan for 30 seconds...");
    delay(kFanSpinupMs);

    float humidity = NAN;
    float temperature = NAN;
    float vocIndex = NAN;
    float noxIndex = NAN;

    error = sen5x.readMeasuredValues(lastMeasurement.pm1p0, lastMeasurement.pm2p5,
                                     lastMeasurement.pm4p0, lastMeasurement.pm10p0,
                                     humidity, temperature, vocIndex, noxIndex);
    if (error) {
        Serial.printf("SEN5x readMeasuredValues failed: %d\n", error);
        sen5x.stopMeasurement();
        return false;
    }

    lastMeasurement.humidity = humidity;
    lastMeasurement.temperature = temperature;
    lastMeasurement.vocIndex = vocIndex;
    lastMeasurement.noxIndex = noxIndex;

    sen5x.stopMeasurement();

    Serial.println("Measurement complete:");
    Serial.printf(" PM1.0: %.1f µg/m³\n", lastMeasurement.pm1p0);
    Serial.printf(" PM2.5: %.1f µg/m³\n", lastMeasurement.pm2p5);
    Serial.printf(" PM4.0: %.1f µg/m³\n", lastMeasurement.pm4p0);
    Serial.printf(" PM10: %.1f µg/m³\n", lastMeasurement.pm10p0);
    Serial.printf(" Temp: %.1f °C, RH: %.1f %%\n", lastMeasurement.temperature,
                  lastMeasurement.humidity);
    Serial.printf(" VOC index: %.1f, NOx index: %.1f\n", lastMeasurement.vocIndex,
                  lastMeasurement.noxIndex);

    return true;
}

bool waitForWifi(int32_t timeoutMs) {
    const uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - start) < static_cast<uint32_t>(timeoutMs)) {
        delay(200);
    }
    return WiFi.status() == WL_CONNECTED;
}

bool connectToKnownNetwork() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);

    for (size_t i = 0; i < kWifiNetworkCount; ++i) {
        const auto& net = kWifiNetworks[i];
        Serial.printf("Trying Wi-Fi network %s...\n", net.ssid);
        WiFi.begin(net.ssid, net.password);
        if (waitForWifi(kWifiConnectTimeoutMs)) {
            Serial.printf("Connected to %s. IP: %s\n", net.ssid, WiFi.localIP().toString().c_str());
            return true;
        }
        Serial.println("Connection timed out, trying next network.");
    }

    Serial.println("Failed to connect to any configured Wi-Fi networks.");
    return false;
}

String buildMeasurementUrl() {
    String url = String(kMeasurementEndpoint);
    url.reserve(256);
    url += "?key=";
    url += kMeasurementKey;
    url += "&pm10p0=";
    url += String(lastMeasurement.pm10p0, 1);
    url += "&pm4p0=";
    url += String(lastMeasurement.pm4p0, 1);
    url += "&pm2p5=";
    url += String(lastMeasurement.pm2p5, 1);
    url += "&pm1p0=";
    url += String(lastMeasurement.pm1p0, 1);
    url += "&temp=";
    url += String(lastMeasurement.temperature, 1);
    url += "&rh=";
    url += String(lastMeasurement.humidity, 1);
    url += "&voc=";
    url += String(lastMeasurement.vocIndex, 1);
    url += "&nox=";
    url += String(lastMeasurement.noxIndex, 1);
    return url;
}

void sendMeasurement() {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("Wi-Fi not connected, skipping upload.");
        return;
    }

    HTTPClient http;
    const String url = buildMeasurementUrl();
    Serial.printf("Sending GET: %s\n", url.c_str());

    if (!http.begin(url)) {
        Serial.println("Failed to build HTTP request.");
        return;
    }

    const int status = http.GET();
    Serial.printf("HTTP status: %d\n", status);
    if (status > 0) {
        Serial.printf("Response: %s\n", http.getString().c_str());
    }
    http.end();
}

void goToDeepSleep() {
    Serial.println("Disconnecting Wi-Fi and entering deep sleep.");
    WiFi.disconnect(true, true);
    esp_sleep_enable_timer_wakeup(kDeepSleepDurationUs);
    esp_deep_sleep_start();
}

}  // namespace

void setup() {
    Serial.begin(115200);
    delay(500);

    Wire.begin();
    Wire.setClock(400000);

    if (!initSensor()) {
        dieAndSleep();
    }

    if (!performMeasurement()) {
        dieAndSleep();
    }

    if (connectToKnownNetwork()) {
        sendMeasurement();
    }

    goToDeepSleep();
}

void loop() {
    // Never reached.
}

