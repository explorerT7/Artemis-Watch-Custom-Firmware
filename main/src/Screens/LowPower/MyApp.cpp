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
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <memory>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <esp_bt.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <esp_log.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char* TAG = "MyApp";

// Restore the CPU to the clock the firmware was configured for, not a hardcoded 240
#if defined(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ)
static constexpr int DefaultCpuMhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
#elif defined(CONFIG_ESP32_DEFAULT_CPU_FREQ_MHZ)
static constexpr int DefaultCpuMhz = CONFIG_ESP32_DEFAULT_CPU_FREQ_MHZ;
#else
static constexpr int DefaultCpuMhz = 240;
#endif
static constexpr int LowPowerCpuMhz = 80;

static constexpr uint8_t LowPowerBrightness = 25;
static constexpr uint8_t FallbackBrightness = 100; // only used if we never saw the pre-low-power value

static constexpr uint64_t PollIntervalMs = 1000;
static constexpr uint64_t SampleIntervalMs = 5ULL * 60ULL * 1000ULL; // one bar per 5 min -> 12 bars = last hour
static constexpr uint64_t TrackingGapMs = 10ULL * 1000ULL;           // bigger gap = screen was closed
static constexpr uint64_t MinRateWindowMs = 60ULL * 1000ULL;
// The Battery class stops sampling while plugged in, and takes a fresh reading
// (resetEma) once it sees the unplug, after its 500 ms hysteresis. A few
// seconds covers that.
static constexpr uint64_t UnplugSettleMs = 3ULL * 1000ULL;
// Right after charging, the battery's voltage is still raised and sinks back
// over several minutes. The percentage is voltage-based, so it falls faster
// than the real drain during that time. Don't measure the rate then.
static constexpr uint64_t RateHoldoffAfterUnplugMs = 10ULL * 60ULL * 1000ULL;
static constexpr int MaxNormalStep = 2; // a bigger drop is a jump, not a real 1% step
static constexpr float MaxPlausibleRate = 100.0f; // %/h, anything above is a bad reading
static constexpr float RateSmoothing = 0.3f;

static uint64_t nowMs() {
    return (uint64_t) (esp_timer_get_time() / 1000);
}

uint8_t MyApp::history[MyApp::GRAPH_SAMPLES];
uint64_t MyApp::lastSampleMs = 0;
bool MyApp::historyStarted = false;
MyApp::RateTracker MyApp::rate;
bool MyApp::wasPluggedIn = false;
uint64_t MyApp::unpluggedAtMs = 0;
bool MyApp::hasLastRealPerc = false;
uint8_t MyApp::lastRealPerc = 0;
bool MyApp::hasPendingRealPerc = false;
uint8_t MyApp::pendingRealPerc = 0;
bool MyApp::hasSavedBrightness = false;
uint8_t MyApp::savedBrightness = 0;
bool MyApp::wifiStoppedByUs = false;
bool MyApp::btDisabledByUs = false;

MyApp::MyApp() : LVScreen(), queue(4) {
    battery = (Battery*) Services.get(Service::Battery);
    Events::listen(Facility::Input, &queue);
    Events::listen(Facility::Battery, &queue);
}

MyApp::~MyApp() {
    // Leftover events are freed by EventQueue's own destructor
    Events::unlisten(&queue);
}

void MyApp::onStart() {
    // Release GPIO hold latches left over from deep sleep.
    // NOTE: this really belongs in the boot code; see notes.
    gpio_deep_sleep_hold_dis();
    int blPinVal = Pins::get(Pin::LedBl);
    if (blPinVal >= 0) gpio_hold_dis((gpio_num_t) blPinVal);
    int pwdnPinVal = Pins::get(Pin::Pwdn);
    if (pwdnPinVal >= 0) gpio_hold_dis((gpio_num_t) pwdnPinVal);

    lv_indev_wait_release(InputLVGL::getInstance()->getIndev());

    lv_obj_set_style_bg_color(obj, lv_color_hex(0x181825), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);

    // Fixed header (outside the scroll container)
    lv_obj_t* title = lv_label_create(obj);
    lv_label_set_text(title, "Power Control");
    lv_obj_set_style_text_color(title, lv_color_hex(0xCBA6F7), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 2);

    lv_obj_t* line = lv_obj_create(obj);
    lv_obj_set_size(line, 120, 1);
    lv_obj_set_style_bg_color(line, lv_color_hex(0x313244), 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 18);

    // Scrollable area below the header. Its scroll range comes from its children,
    // so no manual content height (that call resized the container itself to 219px).
    container = lv_obj_create(obj);
    lv_obj_set_size(container, 128, 108);
    lv_obj_set_pos(container, 0, 20);
    lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(container, 0, 0);
    lv_obj_set_style_pad_all(container, 0, 0);
    lv_obj_set_style_pad_bottom(container, 9, 0);
    lv_obj_add_flag(container, LV_OBJ_FLAG_SCROLLABLE);

    // Battery percentage and voltage; scrolls if it doesn't fit
    percLabel = lv_label_create(container);
    lv_obj_set_width(percLabel, 116);
    lv_label_set_long_mode(percLabel, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(percLabel, lv_color_hex(0x89B4FA), 0);
    lv_obj_align(percLabel, LV_ALIGN_TOP_LEFT, 6, 2);

    // Time estimate; scrolls instead of running off the 128px screen
    timeLabel = lv_label_create(container);
    lv_obj_set_width(timeLabel, 116);
    lv_label_set_long_mode(timeLabel, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(timeLabel, lv_color_hex(0xA6E3A1), 0);
    lv_obj_align(timeLabel, LV_ALIGN_TOP_LEFT, 6, 20);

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

    // Sync switch with Settings (low power is stored as motionDetection == false)
    bool isLowPower = false;
    auto settings = (Settings*) Services.get(Service::Settings);
    if (settings && !settings->get().motionDetection) {
        isLowPower = true;
        lv_obj_add_state(lowPowerSwitch, LV_STATE_CHECKED);
    }
    updateStatusLabel(isLowPower);

    lv_obj_add_event_cb(lowPowerSwitch, [](lv_event_t* e) {
        auto* instance = static_cast<MyApp*>(lv_event_get_user_data(e));
        lv_obj_t* target = lv_event_get_target(e);
        bool enabled = lv_obj_has_state(target, LV_STATE_CHECKED);
        if (instance) {
            instance->setLowPowerMode(enabled);
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    lv_obj_add_event_cb(sleepBtn, [](lv_event_t* e) {
        // Check the wake pin BEFORE turning anything off; a bad pin would mean
        // the device can never wake up again.
        const int wakePinNum = Pins::get(Pin::BtnSelect);
        if (wakePinNum < 0 || !rtc_gpio_is_valid_gpio((gpio_num_t) wakePinNum)) {
            ESP_LOGE(TAG, "Select button is not an RTC GPIO, can't wake from deep sleep");
            return;
        }
        const gpio_num_t wakePin = (gpio_num_t) wakePinNum;

        auto backlight = (BacklightBrightness*) Services.get(Service::Backlight);
        if (backlight) backlight->setBrightness(0);

        esp_wifi_stop();
        if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED) {
            esp_bt_controller_disable();
        }

        gpio_set_direction(wakePin, GPIO_MODE_INPUT);
        gpio_pulldown_en(wakePin);
        gpio_pullup_dis(wakePin);

        // Wait for the button to be released, otherwise we'd wake up immediately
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

    createBatteryGraph();
    updateBatteryDisplay();

    // Auto-scroll to whatever gets focused (this also covers the graph,
    // so it doesn't need its own scroll handler)
    const uint32_t childCount = lv_obj_get_child_cnt(container);
    for (uint32_t i = 0; i < childCount; ++i) {
        lv_obj_add_flag(lv_obj_get_child(container, i), LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    }

    // The switch is the first selectable item, so when it gets focus show the
    // whole top of the list (battery labels included). The default
    // scroll-on-focus only scrolls until the switch itself is visible.
    lv_obj_clear_flag(lowPowerSwitch, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(lowPowerSwitch, [](lv_event_t* e) {
        auto* cont = static_cast<lv_obj_t*>(lv_event_get_user_data(e));
        if (cont) lv_obj_scroll_to_y(cont, 0, LV_ANIM_ON);
    }, LV_EVENT_FOCUSED, container);

    if (inputGroup) {
        lv_group_add_obj(inputGroup, lowPowerSwitch);
        lv_group_add_obj(inputGroup, sleepBtn);
        if (graphContainer) {
            lv_group_add_obj(inputGroup, graphContainer);
        }
        lv_group_focus_obj(lowPowerSwitch);
    }
}

void MyApp::onStop() {
    exiting = true;
}

void MyApp::loop() {
    if (exiting) return;

    // Drain everything queued, not just one event, so the small queue can't fill up
    Event evt;
    while (queue.get(evt, 0)) {
        bool leaving = false;
        if (evt.facility == Facility::Input) {
            auto data = (Input::Data*) evt.data;
            leaving = handleInput(*data);
        } else if (evt.facility == Facility::Battery) {
            auto data = (Battery::Event*) evt.data;
            handleBattery(*data);
        }
        free(evt.data);

        // transition() may already have destroyed this screen, so after it
        // returns, don't touch any member (including the queue). Leftover
        // events are freed in the destructor.
        if (leaving) return;
    }

    const uint64_t now = nowMs();
    if (now - lastPollMs >= PollIntervalMs) {
        lastPollMs = now;
        updateBatteryDisplay();
    }
}

bool MyApp::handleInput(const Input::Data& event) {
    if (exiting) return false;

    if (event.action == Input::Data::Press && event.btn == Input::Alt) {
        exiting = true; // set before transition(), which may delete this screen
        transition([]() {
            return std::make_unique<MainMenu>();
        });
        return true;
    }
    return false;
}

void MyApp::handleBattery(const Battery::Event& event) {
    // Reacting right away keeps the rate timing accurate to the actual change
    updateBatteryDisplay();
}

void MyApp::createBatteryGraph() {
    // 120x90 panel; with 1px border + 4px padding the inner area is 110x80
    graphContainer = lv_obj_create(container);
    lv_obj_set_size(graphContainer, 120, 90);
    lv_obj_align(graphContainer, LV_ALIGN_TOP_MID, 0, 98);
    lv_obj_set_style_bg_color(graphContainer, lv_color_hex(0x1E1E2E), 0);
    lv_obj_set_style_border_color(graphContainer, lv_color_hex(0x313244), 0);
    lv_obj_set_style_border_width(graphContainer, 1, 0);
    lv_obj_set_style_pad_all(graphContainer, 4, 0);

    // Focusable so the encoder can scroll down to it
    lv_obj_add_flag(graphContainer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(graphContainer, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_set_style_outline_color(graphContainer, lv_color_hex(0xFFFFFF), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(graphContainer, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_pad(graphContainer, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_opa(graphContainer, LV_OPA_COVER, LV_STATE_FOCUSED);

    const lv_coord_t barWidth = 6;
    const lv_coord_t gap = 3;
    const lv_coord_t startX = 3;

    for (uint8_t i = 0; i < GRAPH_SAMPLES; i++) {
        barObjs[i] = lv_obj_create(graphContainer);
        lv_obj_set_width(barObjs[i], barWidth);
        lv_obj_set_style_border_width(barObjs[i], 0, 0);
        lv_obj_set_style_radius(barObjs[i], 1, 0);
        lv_obj_clear_flag(barObjs[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(barObjs[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(barObjs[i], LV_OBJ_FLAG_HIDDEN); // hidden until there's a real reading
        lv_obj_align(barObjs[i], LV_ALIGN_BOTTOM_LEFT, startX + i * (barWidth + gap), 0);
    }

    updateBatteryGraph();
}

void MyApp::updateBatteryGraph() {
    if (!graphContainer || !historyStarted) return;

    const lv_coord_t maxHeight = 80;

    for (uint8_t i = 0; i < GRAPH_SAMPLES; i++) {
        if (!barObjs[i]) continue;

        uint8_t val = history[i];
        if (val == NO_SAMPLE) {
            lv_obj_add_flag(barObjs[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(barObjs[i], LV_OBJ_FLAG_HIDDEN);

        if (val == CHARGING_SAMPLE) {
            // Level is unknown while charging, so draw a short marker, not a fake 100% bar
            lv_obj_set_height(barObjs[i], 6);
            lv_obj_set_style_bg_color(barObjs[i], lv_color_hex(0x89B4FA), 0);
            continue;
        }
        if (val > 100) val = 100;

        lv_coord_t h = (val * maxHeight) / 100;
        if (h < 2) h = 2;
        lv_obj_set_height(barObjs[i], h);

        lv_color_t color = (val < 20) ? lv_color_hex(0xF38BA8) :
                           (val < 50) ? lv_color_hex(0xF9E2AF) : lv_color_hex(0xA6E3A1);
        lv_obj_set_style_bg_color(barObjs[i], color, 0);
    }
}

// Rightmost bar is always the live reading. Each time a sample interval passes,
// the bars shift left. Intervals with no reading (screen was closed) stay empty
// instead of being filled with made-up values.
void MyApp::recordHistory(uint8_t perc, uint64_t now) {
    if (!historyStarted) {
        memset(history, NO_SAMPLE, sizeof(history));
        history[GRAPH_SAMPLES - 1] = perc;
        lastSampleMs = now;
        historyStarted = true;
        return;
    }

    const uint64_t steps = (now - lastSampleMs) / SampleIntervalMs;
    if (steps > 0) {
        const uint8_t shift = (steps >= GRAPH_SAMPLES) ? GRAPH_SAMPLES : (uint8_t) steps;
        memmove(history, history + shift, GRAPH_SAMPLES - shift);
        memset(history + (GRAPH_SAMPLES - shift), NO_SAMPLE, shift);
        lastSampleMs += steps * SampleIntervalMs;
    }
    history[GRAPH_SAMPLES - 1] = perc;
}

void MyApp::updateRate(uint8_t perc, uint64_t now) {
    RateTracker& r = rate;

    // First reading, or we weren't watching for a while (screen closed, or
    // plugged in). We don't know when the last change happened, so keep the
    // known rate but start a fresh measurement window.
    const bool gap = !r.started || r.lastPerc < 0 || (now - r.lastSeenMs > TrackingGapMs);
    r.started = true;
    r.lastSeenMs = now;
    if (gap) {
        r.anchored = false;
        r.lastPerc = perc;
        return;
    }

    if (perc == r.lastPerc) return;

    const int delta = (int) perc - r.lastPerc;
    r.lastPerc = perc;

    // A rise, or a drop bigger than a normal step, is noise or a jump. It isn't
    // a clean step edge, so drop the window and wait for the next real step.
    if (delta > 0 || -delta > MaxNormalStep) {
        r.anchored = false;
        return;
    }

    // Start the window exactly on a real step
    if (!r.anchored) {
        r.anchorPerc = perc;
        r.anchorMs = now;
        r.anchored = true;
        return;
    }

    const uint64_t elapsed = now - r.anchorMs;
    if (elapsed < MinRateWindowMs) return; // too short to be meaningful, keep accumulating

    const float hours = (float) elapsed / 3600000.0f;
    const float measured = (float) (r.anchorPerc - (int) perc) / hours;
    r.anchorPerc = perc;
    r.anchorMs = now;

    if (measured <= 0.0f || measured > MaxPlausibleRate) return;

    r.pctPerHour = r.valid ? r.pctPerHour + RateSmoothing * (measured - r.pctPerHour) : measured;
    r.valid = true;
}

void MyApp::updateBatteryDisplay() {
    if (!battery) return;

    const auto state = battery->getChargingState();
    const uint64_t now = nowMs();

    // The BMS reports 100% the whole time the battery is plugged in, so a
    // reading taken while plugged in says nothing about the real level.
    const bool pluggedIn = (state == Battery::ChargingState::Charging ||
                            state == Battery::ChargingState::Full);

    if (pluggedIn) {
        wasPluggedIn = true;
        hasPendingRealPerc = false; // may already include the charger's voltage
        rate.lastPerc = -1; // forces a fresh window after unplugging; the known rate is kept
        rate.anchored = false;
        recordHistory(CHARGING_SAMPLE, now);
        updateBatteryGraph();

        if (state == Battery::ChargingState::Full) {
            if (percLabel) lv_label_set_text(percLabel, "Battery: full");
            if (timeLabel) lv_label_set_text(timeLabel, "Fully charged");
        } else {
            if (percLabel) lv_label_set_text(percLabel, "Battery: charging");
            if (timeLabel) {
                if (hasLastRealPerc) {
                    lv_label_set_text_fmt(timeLabel, "Was %u%% when plugged in", (unsigned) lastRealPerc);
                } else {
                    lv_label_set_text(timeLabel, "Level unknown while charging");
                }
            }
        }
        return;
    }

    if (wasPluggedIn) {
        wasPluggedIn = false;
        unpluggedAtMs = now;
    }

    // Right after unplugging, the reading is still falling from the fake 100%
    const bool settling = (unpluggedAtMs != 0) && (now - unpluggedAtMs < UnplugSettleMs);
    if (settling) {
        recordHistory(NO_SAMPLE, now);
        updateBatteryGraph();
        if (percLabel) lv_label_set_text(percLabel, "Battery: --%");
        if (timeLabel) lv_label_set_text(timeLabel, "Reading battery...");
        return;
    }

    uint8_t perc = battery->getPerc();
    if (perc > 100) perc = 100;

    // The charger is detected ~500 ms after plugging in, and Battery keeps
    // sampling (reading the charger's voltage) until then. So for "was X% when
    // plugged in", use the reading from one poll earlier, which is from before the plug.
    if (hasPendingRealPerc) {
        lastRealPerc = pendingRealPerc;
        hasLastRealPerc = true;
    }
    pendingRealPerc = perc;
    hasPendingRealPerc = true;

    recordHistory(perc, now);
    const bool rateHoldoff = (unpluggedAtMs != 0) && (now - unpluggedAtMs < RateHoldoffAfterUnplugMs);
    if (rateHoldoff) {
        rate.lastPerc = -1; // keep the known rate, just don't measure yet
        rate.anchored = false;
    } else {
        updateRate(perc, now);
    }
    updateBatteryGraph();

    if (percLabel) {
        const uint16_t mv = battery->getVoltage();
        char vbuf[24] = "";
        if (mv != 0) {
            // At 0% / 100% the reading is capped, so the real voltage may be beyond it
            const char* bound = (perc >= 100) ? ">=" : (perc == 0) ? "<=" : "";
            const unsigned cv = ((unsigned) mv + 5) / 10; // hundredths of a volt, rounded
            snprintf(vbuf, sizeof(vbuf), " (%s%u.%02uV)", bound, cv / 100, cv % 100);
        }
        char pbuf[40];
        snprintf(pbuf, sizeof(pbuf), "Battery: %u%%%s", (unsigned) perc, vbuf);
        lv_label_set_text(percLabel, pbuf);
    }
    if (!timeLabel) return;

    // The time estimate comes only from the measured drain rate. Until there is one, say so.
    if (!rate.valid) {
        lv_label_set_text(timeLabel, "Measuring drain...");
        return;
    }

    const uint32_t mins = (uint32_t) lroundf((float) perc / rate.pctPerHour * 60.0f);

    char buf[48];
    if (mins > 99 * 60 + 59) {
        snprintf(buf, sizeof(buf), "Left >99h (-%.1f%%/h)", rate.pctPerHour);
    } else {
        snprintf(buf, sizeof(buf), "Left ~%luh %02lum (-%.1f%%/h)",
                 (unsigned long) (mins / 60), (unsigned long) (mins % 60), rate.pctPerHour);
    }
    lv_label_set_text(timeLabel, buf);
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
            // Remember the user's brightness even if it's already low,
            // so turning low power off doesn't jump to a different value
            savedBrightness = setts.screenBrightness;
            hasSavedBrightness = true;
            if (setts.screenBrightness > LowPowerBrightness) {
                setts.screenBrightness = LowPowerBrightness;
            }
        } else {
            setts.screenBrightness = hasSavedBrightness ? savedBrightness : FallbackBrightness;
            hasSavedBrightness = false;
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

    // Only turn radios back on if this screen was the one that turned them off
    if (enabled) {
        if (esp_wifi_stop() == ESP_OK) {
            wifiStoppedByUs = true;
        }
        if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED &&
            esp_bt_controller_disable() == ESP_OK) {
            btDisabledByUs = true;
        }
    } else {
        if (btDisabledByUs) {
            if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED) {
                esp_err_t err = esp_bt_controller_enable(ESP_BT_MODE_BLE);
                if (err != ESP_OK) {
                    ESP_LOGW(TAG, "BT re-enable failed: %s", esp_err_to_name(err));
                }
            }
            btDisabledByUs = false;
        }
        if (wifiStoppedByUs) {
            esp_err_t err = esp_wifi_start();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "WiFi restart failed: %s", esp_err_to_name(err));
            }
            wifiStoppedByUs = false;
        }
    }

    const int targetMhz = enabled ? LowPowerCpuMhz : DefaultCpuMhz;
    esp_pm_config_t pm_config = {
        .max_freq_mhz = targetMhz,
        .min_freq_mhz = targetMhz,
        .light_sleep_enable = false
    };
    esp_err_t err = esp_pm_configure(&pm_config);
    if (err != ESP_OK) {
        // Fails with ESP_ERR_NOT_SUPPORTED when CONFIG_PM_ENABLE is off in sdkconfig
        ESP_LOGW(TAG, "CPU clock change to %d MHz failed: %s", targetMhz, esp_err_to_name(err));
    }
}
