#ifndef BATCONTROLLER_FIRMWARE_MYAPP_H
#define BATCONTROLLER_FIRMWARE_MYAPP_H

#include "LV_Interface/LVScreen.h"
#include "Util/Events.h"
#include "Devices/Input.h"
#include "Devices/Battery.h"
#include <cstdint>

class MyApp : public LVScreen {
public:
    MyApp();
    ~MyApp() override;

protected:
    void onStart() override;
    void onStop() override;
    void loop() override;

private:
    EventQueue queue;
    Battery* battery = nullptr;
    lv_obj_t* container = nullptr; // Scroll container matching SettingsScreen pattern
    lv_obj_t* percLabel = nullptr;
    lv_obj_t* timeLabel = nullptr;
    lv_obj_t* lowPowerSwitch = nullptr;
    lv_obj_t* statusLabel = nullptr;

    uint64_t lastPollMs = 0;
    bool exiting = false; // set once a transition away has started

    // Mini battery graph: one bar per sample interval, newest on the right
    static constexpr uint8_t GRAPH_SAMPLES = 12;
    static constexpr uint8_t NO_SAMPLE = 0xFF;       // slot with no real reading -> bar hidden
    static constexpr uint8_t CHARGING_SAMPLE = 0xFE; // plugged in, level unknown (BMS reports 100%)
    lv_obj_t* graphContainer = nullptr;
    lv_obj_t* barObjs[GRAPH_SAMPLES] = {nullptr};

    // Everything below is static so it survives leaving and re-opening the screen
    // (the screen object is destroyed on every transition). It does not survive a reboot.
    static uint8_t history[GRAPH_SAMPLES];
    static uint64_t lastSampleMs;
    static bool historyStarted;

    // Discharge rate, measured between two percentage changes so the timing
    // isn't skewed by where inside a 1% step the measurement started.
    // Only tracked while unplugged: the BMS reports 100% whenever charging.
    struct RateTracker {
        bool started = false;
        int16_t lastPerc = -1;
        uint64_t lastSeenMs = 0;
        bool anchored = false;
        int16_t anchorPerc = -1;
        uint64_t anchorMs = 0;
        bool valid = false;
        float pctPerHour = 0.0f;
    };
    static RateTracker rate;

    // Plug state, used to throw away the fake 100% and the settling period after unplugging
    static bool wasPluggedIn;
    static uint64_t unpluggedAtMs;
    static bool hasLastRealPerc;
    static uint8_t lastRealPerc; // last trustworthy reading before plugging in
    static bool hasPendingRealPerc;
    static uint8_t pendingRealPerc; // newest reading, promoted to lastRealPerc one poll later

    // Low power mode bookkeeping, so turning it off restores what was there before
    static bool hasSavedBrightness;
    static uint8_t savedBrightness;
    static bool wifiStoppedByUs;
    static bool btDisabledByUs;

    bool handleInput(const Input::Data& event); // true if it started a transition
    void handleBattery(const Battery::Event& event);
    void updateBatteryDisplay();
    void recordHistory(uint8_t perc, uint64_t now);
    void updateRate(uint8_t perc, uint64_t now);
    void setLowPowerMode(bool enabled);
    void updateStatusLabel(bool enabled);
    void createBatteryGraph();
    void updateBatteryGraph();
};

#endif // BATCONTROLLER_FIRMWARE_MYAPP_H
