#include "MyApp.h"
#include "Screens/MainMenu/MainMenu.h"
#include "LV_Interface/InputLVGL.h"
#include "Devices/Input.h"
#include "Devices/IMU.h"
#include "Services/BacklightBrightness.h"
#include "Util/Services.h"
#include "Settings/Settings.h"
#include <Pins.hpp>
#include <cstdio>
#include <cmath>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <esp_bt.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

MyApp::MyApp() : LVScreen(), queue(4) {
    battery = (Battery*) Services.get(Service::Battery);
    Events::listen(Facility::Input, &queue);
    Events::listen(Facility::Battery, &queue);
}

MyApp::~MyApp() {
    Events::unlisten(&queue);
}

void MyApp::onStart() {
    // Release GPIO hold latches lingering from deep sleep wakeup
    gpio_deep_sleep_hold_dis();
    int blPinVal = Pins::get(Pin::LedBl);
    if (blPinVal >= 0) gpio_hold_dis((gpio_num_t) blPinVal);
    int pwdnPinVal = Pins::get(Pin::Pwdn);
    if (pwdnPinVal >= 0) gpio_hold_dis((gpio_num_t) pwdnPinVal);

    lv_indev_wait_release(InputLVGL::getInstance()->getIndev());

    // Dark background matching theme
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x181825), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);

    // Fixed Header Elements (pinned outside scroll container)
    lv_obj_t* title = lv_label_create(obj);
    lv_label_set_text(title, "Power Control");
    lv_obj_set_style_text_color(title, lv_color_hex(0xCBA6F7), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 2);

    lv_obj_t* line = lv_obj_create(obj);
    lv_obj_set_size(line, 120, 1);
    lv_obj_set_style_bg_color(line, lv_color_hex(0x313244), 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 18);

    // Dedicated scrollable sub-container (matches SettingsScreen layout)
    container = lv_obj_create(obj);
    lv_obj_set_size(container, 128, 108);
    lv_obj_set_pos(container, 0, 20);
    lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(container, 0, 0);
    lv_obj_set_style_pad_all(container, 0, 0);
    // Adjusted bottom padding so elements don't get truncated[cite: 17]
    lv_obj_set_style_pad_bottom(container, 9, 0);
    // Expanded canvas height so LVGL allows full top-to-bottom navigation[cite: 17]
    lv_obj_set_content_height(container, 210);
    lv_obj_add_flag(container, LV_OBJ_FLAG_SCROLLABLE);

    // Voltage Label
    voltageLabel = lv_label_create(container);
    lv_obj_set_style_text_color(voltageLabel, lv_color_hex(0x89B4FA), 0);
    lv_obj_align(voltageLabel, LV_ALIGN_TOP_LEFT, 6, 2);

    // Remaining Time / Status Label
    timeLabel = lv_label_create(container);
    lv_obj_set_style_text_color(timeLabel, lv_color_hex(0xA6E3A1), 0);
    lv_obj_align(timeLabel, LV_ALIGN_TOP_LEFT, 6, 20);

    // Inner Separator Line
    lv_obj_t* line2 = lv_obj_create(container);
    lv_obj_set_size(line2, 120, 1);
    lv_obj_set_style_bg_color(line2, lv_color_hex(0x313244), 0);
    lv_obj_set_style_border_width(line2, 0, 0);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 40);

    // ---------------- Low Power Mode Row ----------------
    lv_obj_t* sw_label = lv_label_create(container);
    lv_label_set_text(sw_label, "Low Power");
    lv_obj_set_style_text_color(sw_label, lv_color_hex(0xCDD6F4), 0);
    lv_obj_align(sw_label, LV_ALIGN_TOP_LEFT, 6, 48);

    statusLabel = lv_label_create(container);
    lv_obj_align(statusLabel, LV_ALIGN_TOP_RIGHT, -42, 48);

    lowPowerSwitch = lv_switch_create(container);
    lv_obj_set_size(lowPowerSwitch, 32, 16);
    lv_obj_align(lowPowerSwitch, LV_ALIGN_TOP_RIGHT, -6, 46);

    lv_obj_set_style_outline_color(lowPowerSwitch, lv_color_hex(0xFFFFFF), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(lowPowerSwitch, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_pad(lowPowerSwitch, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_opa(lowPowerSwitch, LV_OPA_COVER, LV_STATE_FOCUSED);

    // ---------------- Deep Sleep Row ----------------
    lv_obj_t* sleep_label = lv_label_create(container);
    lv_label_set_text(sleep_label, "Deep Sleep");
    lv_obj_set_style_text_color(sleep_label, lv_color_hex(0xCDD6F4), 0);
    lv_obj_align(sleep_label, LV_ALIGN_TOP_LEFT, 6, 76);

    lv_obj_t* sleepBtn = lv_obj_create(container);
    lv_obj_set_size(sleepBtn, 42, 20);
    lv_obj_align(sleepBtn, LV_ALIGN_TOP_RIGHT, -6, 73);
    lv_obj_set_style_bg_color(sleepBtn, lv_color_hex(0xF38BA8), 0);
    lv_obj_set_style_pad_all(sleepBtn, 0, 0);
    lv_obj_clear_flag(sleepBtn, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_set_style_outline_color(sleepBtn, lv_color_hex(0xFFFFFF), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(sleepBtn, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_pad(sleepBtn, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_opa(sleepBtn, LV_OPA_COVER, LV_STATE_FOCUSED);

    lv_obj_t* btn_text = lv_label_create(sleepBtn);
    lv_label_set_text(btn_text, "Sleep");
    lv_obj_set_style_text_color(btn_text, lv_color_hex(0x11111B), 0);
    lv_obj_center(btn_text);

    // Sync switch and status label state with Settings service
    bool isLowPower = false;
    auto settings = (Settings*) Services.get(Service::Settings);
    if (settings && !settings->get().motionDetection) {
        isLowPower = true;
        lv_obj_add_state(lowPowerSwitch, LV_STATE_CHECKED);
    }
    updateStatusLabel(isLowPower);

    // Switch Event Callback
    lv_obj_add_event_cb(lowPowerSwitch, [](lv_event_t* e) {
        auto* instance = static_cast<MyApp*>(lv_event_get_user_data(e));
        lv_obj_t* target = lv_event_get_target(e);
        bool enabled = lv_obj_has_state(target, LV_STATE_CHECKED);

        if (instance) {
            instance->setLowPowerMode(enabled);
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    // Sleep Button Event Callback
    lv_obj_add_event_cb(sleepBtn, [](lv_event_t* e) {
        auto backlight = (BacklightBrightness*) Services.get(Service::Backlight);
        if (backlight) backlight->setBrightness(0);

        esp_wifi_stop();
        esp_bt_controller_disable();

        gpio_num_t wakePin = (gpio_num_t) Pins::get(Pin::BtnSelect);

        gpio_set_direction(wakePin, GPIO_MODE_INPUT);
        gpio_pulldown_en(wakePin);
        gpio_pullup_dis(wakePin);

        while (gpio_get_level(wakePin) == 1) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        vTaskDelay(pdMS_TO_TICKS(100));

        int blPin = Pins::get(Pin::LedBl);
        if (blPin >= 0) {
            gpio_num_t pin = (gpio_num_t) blPin;
            gpio_reset_pin(pin);
            gpio_set_direction(pin, GPIO_MODE_OUTPUT);
            gpio_set_level(pin, 0);
            gpio_hold_en(pin);
        }

        int pwdnPin = Pins::get(Pin::Pwdn);
        if (pwdnPin >= 0) {
            gpio_num_t pin = (gpio_num_t) pwdnPin;
            gpio_reset_pin(pin);
            gpio_set_direction(pin, GPIO_MODE_OUTPUT);
            gpio_set_level(pin, 0);
            gpio_hold_en(pin);
        }

        gpio_deep_sleep_hold_en();

        rtc_gpio_pulldown_en(wakePin);
        rtc_gpio_pullup_dis(wakePin);
        esp_sleep_enable_ext0_wakeup(wakePin, 1);

        esp_deep_sleep_start();
    }, LV_EVENT_CLICKED, nullptr);

    // Build graph inside sub-container
    updateBatteryDisplay();
    createBatteryGraph();

    // Enable auto-scroll on focus for ALL interactive elements inside container[cite: 17]
    for (int i = 0; i < lv_obj_get_child_cnt(container); ++i) {
        lv_obj_t* child = lv_obj_get_child(container, i);
        lv_obj_add_flag(child, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    }

    // Register interactive controls to input navigation group (including graphContainer)[cite: 17]
    if (inputGroup) {
        lv_group_add_obj(inputGroup, lowPowerSwitch);
        lv_group_add_obj(inputGroup, sleepBtn);
        if (graphContainer) {
            lv_group_add_obj(inputGroup, graphContainer);
        }
        lv_group_focus_obj(lowPowerSwitch);
    }
}

void MyApp::onStop() {}

void MyApp::loop() {
    Event evt;
    if (queue.get(evt, 0)) {
        if (evt.facility == Facility::Input) {
            auto data = (Input::Data*) evt.data;
            handleInput(*data);
        }
        else if (evt.facility == Facility::Battery) {
            auto data = (Battery::Event*) evt.data;
            handleBattery(*data);
        }
        free(evt.data);
    }

    static uint32_t lastPoll = 0;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000ULL);
    if (now - lastPoll >= 1000) {
        lastPoll = now;
        updateBatteryDisplay();
    }
}

void MyApp::handleInput(const Input::Data& event) {
    if (event.action == Input::Data::Press && event.btn == Input::Alt) {
        transition([]() {
            return std::make_unique<MainMenu>();
        });
    }
}

void MyApp::handleBattery(const Battery::Event& event) {
    updateBatteryDisplay();
}

void MyApp::createBatteryGraph() {
    // Outer container panel scaled to 120x90[cite: 17]
    graphContainer = lv_obj_create(container);
    lv_obj_set_size(graphContainer, 120, 90);
    lv_obj_align(graphContainer, LV_ALIGN_TOP_MID, 0, 98);
    lv_obj_set_style_bg_color(graphContainer, lv_color_hex(0x1E1E2E), 0);
    lv_obj_set_style_border_color(graphContainer, lv_color_hex(0x313244), 0);
    lv_obj_set_style_border_width(graphContainer, 1, 0);
    lv_obj_set_style_pad_all(graphContainer, 4, 0);
    
    // Make container clickable and scrollable on focus so the group can select it[cite: 17]
    lv_obj_add_flag(graphContainer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(graphContainer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(graphContainer, LV_OBJ_FLAG_SCROLL_ON_FOCUS);

    // Focus ring styling for encoder selection[cite: 17]
    lv_obj_set_style_outline_color(graphContainer, lv_color_hex(0xFFFFFF), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(graphContainer, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_pad(graphContainer, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_opa(graphContainer, LV_OPA_COVER, LV_STATE_FOCUSED);

    // Automatically scroll container to show graph when focused[cite: 17]
    lv_obj_add_event_cb(graphContainer, [](lv_event_t* e) {
        lv_obj_t* graph = lv_event_get_target(e);
        lv_obj_scroll_to_view(graph, LV_ANIM_ON);
    }, LV_EVENT_FOCUSED, nullptr);

    const lv_coord_t barWidth = 6;
    const lv_coord_t gap = 3;
    const lv_coord_t startX = 3;

    for (uint8_t i = 0; i < GRAPH_SAMPLES; i++) {
        barObjs[i] = lv_obj_create(graphContainer);
        lv_obj_set_width(barObjs[i], barWidth);
        lv_obj_set_style_border_width(barObjs[i], 0, 0);
        lv_obj_set_style_radius(barObjs[i], 1, 0);
        lv_obj_clear_flag(barObjs[i], LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_align(barObjs[i], LV_ALIGN_BOTTOM_LEFT, startX + i * (barWidth + gap), 0);
    }

    updateBatteryGraph();
}

void MyApp::updateBatteryGraph() {
    if (!graphContainer) return;

    // Scaled max height to fit within the 90px height container[cite: 17]
    const lv_coord_t maxHeight = 80;

    for (uint8_t i = 0; i < GRAPH_SAMPLES; i++) {
        if (!barObjs[i]) continue;

        uint8_t val = batteryHistory[i];
        if (val > 100) val = 100;

        lv_coord_t h = (val * maxHeight) / 100;
        if (h < 2) h = 2;

        lv_obj_set_height(barObjs[i], h);

        lv_color_t color = (val < 20) ? lv_color_hex(0xF38BA8) :
                          (val < 50) ? lv_color_hex(0xF9E2AF) : lv_color_hex(0xA6E3A1);

        lv_obj_set_style_bg_color(barObjs[i], color, 0);
    }
}

void MyApp::updateBatteryDisplay() {
    if (!battery) return;

    static int16_t s_initialPerc = -1;
    static uint32_t s_lastRateCheckTime = 0;
    static float s_currentRate = 0.0f;
    static bool s_wasCharging = false;
    static bool s_hasValidRate = false;

    uint8_t perc = battery->getPerc();
    auto state = battery->getChargingState();
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000ULL);
    bool isCurrentlyCharging = (state == Battery::ChargingState::Charging);

    batteryHistory[GRAPH_SAMPLES - 1] = perc;
    updateBatteryGraph();

    if (s_initialPerc == -1 || isCurrentlyCharging != s_wasCharging) {
        s_initialPerc = perc;
        s_lastRateCheckTime = now;
        s_wasCharging = isCurrentlyCharging;
        s_currentRate = 0.0f;
        s_hasValidRate = false;
    } else {
        uint32_t elapsedMs = now - s_lastRateCheckTime;

        if (elapsedMs >= 180000 && perc != s_initialPerc) {
            float hours = (float)elapsedMs / 3600000.0f;
            int16_t diff = std::abs((int16_t)perc - s_initialPerc);
            float measuredRate = (float)diff / hours;

            if (measuredRate <= 50.0f) {
                if (!s_hasValidRate) {
                    s_currentRate = measuredRate;
                    s_hasValidRate = true;
                } else {
                    s_currentRate = (s_currentRate * 0.8f) + (measuredRate * 0.2f);
                }
            }
        }
    }

    uint16_t estimatedMv = 3600 + ((uint32_t)perc * 600 / 100);
    uint16_t volts = estimatedMv / 1000;
    uint16_t decimals = (estimatedMv % 1000) / 10;

    if (voltageLabel) {
        lv_label_set_text_fmt(voltageLabel, "Voltage: %u.%02uV (%u%%)", volts, decimals, perc);
    }

    if (timeLabel) {
        char buf[64];
        if (state == Battery::ChargingState::Charging) {
            uint16_t minsToFull = ((100 - perc) * 120) / 100;
            if (s_hasValidRate) {
                snprintf(buf, sizeof(buf), "Chg: ~%uh %02um (+%.1f%%/h)", minsToFull / 60, minsToFull % 60, s_currentRate);
            } else {
                snprintf(buf, sizeof(buf), "Chg: ~%uh %02um (Calc...)", minsToFull / 60, minsToFull % 60);
            }
            lv_label_set_text(timeLabel, buf);
        } else if (state == Battery::ChargingState::Full) {
            lv_label_set_text(timeLabel, "Status: Fully Charged");
        } else {
            uint16_t minsRemaining = (perc * 300) / 100;
            if (s_hasValidRate) {
                snprintf(buf, sizeof(buf), "Rem: ~%uh %02um (%.1f%%/h)", minsRemaining / 60, minsRemaining % 60, s_currentRate);
            } else {
                snprintf(buf, sizeof(buf), "Rem: ~%uh %02um (Calc...)", minsRemaining / 60, minsRemaining % 60);
            }
            lv_label_set_text(timeLabel, buf);
        }
    }
}

void MyApp::updateStatusLabel(bool enabled) {
    if (!statusLabel) return;

    if (enabled) {
        lv_label_set_text(statusLabel, "ON");
        lv_obj_set_style_text_color(statusLabel, lv_color_hex(0xA6E3A1), 0);
    } else {
        lv_label_set_text(statusLabel, "OFF");
        lv_obj_set_style_text_color(statusLabel, lv_color_hex(0xF38BA8), 0);
    }
}

void MyApp::setLowPowerMode(bool enabled) {
    updateStatusLabel(enabled);

    auto settings = (Settings*) Services.get(Service::Settings);
    auto backlight = (BacklightBrightness*) Services.get(Service::Backlight);

    if (settings) {
        SettingsStruct setts = settings->get();
        setts.motionDetection = !enabled;

        if (enabled) {
            if (setts.screenBrightness > 25) {
                savedBrightness = setts.screenBrightness;
            }
            setts.screenBrightness = 25;
        } else {
            setts.screenBrightness = savedBrightness;
        }

        settings->set(setts);
        settings->store();

        if (backlight) {
            backlight->setBrightness(setts.screenBrightness);
        }
    }

    auto imu = (IMU*) Services.get(Service::IMU);
    if (imu) {
        if (enabled) {
            imu->shutdown();
        } else {
            imu->init();
        }
    }

    if (enabled) {
        wifi_mode_t mode;
        if (esp_wifi_get_mode(&mode) == ESP_OK) {
            esp_wifi_stop();
        }

        if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED) {
            esp_bt_controller_disable();
        }
    } else {
        if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED) {
            esp_bt_controller_enable(ESP_BT_MODE_BLE);
        }

        wifi_mode_t mode;
        if (esp_wifi_get_mode(&mode) == ESP_OK) {
            esp_wifi_start();
        }
    }

    int targetMhz = enabled ? 80 : 240;
    esp_pm_config_t pm_config = {
        .max_freq_mhz = targetMhz,
        .min_freq_mhz = targetMhz,
        .light_sleep_enable = false
    };
    esp_pm_configure(&pm_config);
}