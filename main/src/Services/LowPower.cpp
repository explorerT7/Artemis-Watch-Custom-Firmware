#include "LowPower.h"
#include "Pins.hpp"
#include "Util/Services.h"
#include "Devices/IMU.h"
#include "Services/BacklightBrightness.h"
#include "BLE/ConMan.h"
#include <sdkconfig.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_log.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char* TAG = "LowPower";

// Restore the CPU to the clock the firmware was configured for, not a hardcoded 240
#if defined(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ)
static constexpr int DefaultCpuMhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
#elif defined(CONFIG_ESP32_DEFAULT_CPU_FREQ_MHZ)
static constexpr int DefaultCpuMhz = CONFIG_ESP32_DEFAULT_CPU_FREQ_MHZ;
#else
static constexpr int DefaultCpuMhz = 240;
#endif
static constexpr int LowPowerCpuMhz = 80;

static bool active = false;
static bool wifiStoppedByUs = false;

void LowPower::onBoot(){
	gpio_deep_sleep_hold_dis();

	const int blPin = Pins::get(Pin::LedBl);
	if(blPin >= 0) gpio_hold_dis((gpio_num_t) blPin);

	const int pwdnPin = Pins::get(Pin::Pwdn);
	if(pwdnPin >= 0) gpio_hold_dis((gpio_num_t) pwdnPin);
}

bool LowPower::isActive(){
	return active;
}

void LowPower::apply(bool enabled){
	if(enabled == active) return;
	active = enabled;

	auto imu = (IMU*) Services.get(Service::IMU);
	if(imu){
		if(enabled){
			imu->shutdown();
		}else{
			imu->init();
		}
	}

	// Bluetooth: stop advertising unless a client is connected (handled in ConMan, which also
	// keeps it off after a connected client leaves)
	ConMan.setQuiet(enabled);

	// Only restart WiFi if this is what stopped it
	if(enabled){
		if(esp_wifi_stop() == ESP_OK){
			wifiStoppedByUs = true;
		}
	}else if(wifiStoppedByUs){
		const esp_err_t err = esp_wifi_start();
		if(err != ESP_OK){
			ESP_LOGW(TAG, "WiFi restart failed: %s", esp_err_to_name(err));
		}
		wifiStoppedByUs = false;
	}

	const int targetMhz = enabled ? LowPowerCpuMhz : DefaultCpuMhz;
	esp_pm_config_t pmConfig = {
			.max_freq_mhz = targetMhz,
			.min_freq_mhz = targetMhz,
			.light_sleep_enable = false
	};
	const esp_err_t err = esp_pm_configure(&pmConfig);
	if(err != ESP_OK){
		// Fails with ESP_ERR_NOT_SUPPORTED when CONFIG_PM_ENABLE is off in sdkconfig
		ESP_LOGW(TAG, "CPU clock change to %d MHz failed: %s", targetMhz, esp_err_to_name(err));
	}
}

void LowPower::deepSleep(){
	// Check the wake pin BEFORE turning anything off; a bad pin would mean the device can
	// never wake up again.
	const int wakePinNum = Pins::get(Pin::BtnSelect);
	if(wakePinNum < 0 || !rtc_gpio_is_valid_gpio((gpio_num_t) wakePinNum)){
		ESP_LOGE(TAG, "Select button is not an RTC GPIO, can't wake from deep sleep");
		return;
	}
	const gpio_num_t wakePin = (gpio_num_t) wakePinNum;

	auto backlight = (BacklightBrightness*) Services.get(Service::Backlight);
	if(backlight) backlight->setBrightness(0);

	esp_wifi_stop();
	// Bluetooth is left alone: its BLE stack is running, and pulling the controller out
	// from under it can hang. Deep sleep powers the radio down by itself.

	gpio_set_direction(wakePin, GPIO_MODE_INPUT);
	gpio_pulldown_en(wakePin);
	gpio_pullup_dis(wakePin);

	// Wait for the button to be released, otherwise we'd wake up immediately
	while(gpio_get_level(wakePin) == 1){
		vTaskDelay(pdMS_TO_TICKS(10));
	}
	vTaskDelay(pdMS_TO_TICKS(100));

	const int blPin = Pins::get(Pin::LedBl);
	if(blPin >= 0){
		const gpio_num_t pin = (gpio_num_t) blPin;
		gpio_reset_pin(pin);
		gpio_set_direction(pin, GPIO_MODE_OUTPUT);
		gpio_set_level(pin, 0);
		gpio_hold_en(pin);
	}

	const int pwdnPin = Pins::get(Pin::Pwdn);
	if(pwdnPin >= 0){
		const gpio_num_t pin = (gpio_num_t) pwdnPin;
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
}
