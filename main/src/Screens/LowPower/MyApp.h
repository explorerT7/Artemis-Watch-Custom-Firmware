#ifndef BATCONTROLLER_FIRMWARE_MYAPP_H
#define BATCONTROLLER_FIRMWARE_MYAPP_H

#include "LV_Interface/LVScreen.h"
#include "Util/Events.h"
#include "Devices/Input.h"
#include "Devices/Battery.h"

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
    lv_obj_t* voltageLabel = nullptr;
    lv_obj_t* timeLabel = nullptr;
    lv_obj_t* lowPowerSwitch = nullptr;
    lv_obj_t* statusLabel = nullptr;
    uint8_t savedBrightness = 100;

    // Discharge rate tracking
    uint32_t lastRateCheckTime = 0;
    int16_t initialPerc = -1;
    float currentRate = 0.0f;
    Battery::ChargingState lastState = Battery::ChargingState::Charging;

    // Mini Battery Graph
    static constexpr uint8_t GRAPH_SAMPLES = 12;
    lv_obj_t* graphContainer = nullptr;
    lv_obj_t* barObjs[GRAPH_SAMPLES] = {nullptr};
    uint8_t batteryHistory[GRAPH_SAMPLES] = {100, 95, 88, 80, 72, 65, 50, 42, 35, 60, 85, 98};

    void handleInput(const Input::Data& event);
    void handleBattery(const Battery::Event& event);
    void updateBatteryDisplay();
    void setLowPowerMode(bool enabled);
    void updateStatusLabel(bool enabled);
    void createBatteryGraph();
    void updateBatteryGraph();
};

#endif // BATCONTROLLER_FIRMWARE_MYAPP_H