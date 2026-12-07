#include "Survival.h"
#include "Util/Events.h"
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_pm.h>
#include <esp_timer.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstdlib>

static const char* TAG = "Survival";

// RTC memory: kept across esp_restart(), lost on power cut
static RTC_NOINIT_ATTR uint32_t survivalMagic;
static constexpr uint32_t Magic = 0x53525656;

static constexpr uint32_t CheckIntervalMs = 5000;
// Readings must stay past the threshold this long before acting. Filters out
// voltage dips under load and the moment right after unplugging, when the
// percentage can briefly still be the stale pre-charge value.
static constexpr uint64_t EnterDebounceMs = 30 * 1000;
static constexpr uint64_t ShutdownDebounceMs = 10 * 1000;

extern void shutdown(); // main.cpp: shutdown screen, then power off

static bool readFlag(){
	// RTC_NOINIT memory holds garbage after power-on, so only trust it after a software reset
	const bool active = (esp_reset_reason() == ESP_RST_SW) && (survivalMagic == Magic);
	if(!active){
		survivalMagic = 0;
	}
	return active;
}

bool Survival::isActive(){
	static const bool active = readFlag();
	return active;
}

void Survival::enter(){
	ESP_LOGW(TAG, "Battery low, rebooting into survival mode");
	survivalMagic = Magic;
	vTaskDelay(pdMS_TO_TICKS(100)); // let the log flush
	esp_restart();
}

void Survival::leave(){
	ESP_LOGI(TAG, "Charger connected, rebooting into normal mode");
	survivalMagic = 0;
	vTaskDelay(pdMS_TO_TICKS(100));
	esp_restart();
}

void Survival::applyCpuLimit(){
	esp_pm_config_t cfg = {
			.max_freq_mhz = CpuMhz,
			.min_freq_mhz = CpuMhz,
			.light_sleep_enable = false
	};
	const esp_err_t err = esp_pm_configure(&cfg);
	if(err != ESP_OK){
		ESP_LOGW(TAG, "Couldn't set CPU to %d MHz: %s (is CONFIG_PM_ENABLE on?)", CpuMhz, esp_err_to_name(err));
	}
}

static void monitorTask(void* arg){
	auto battery = static_cast<Battery*>(arg);
	const bool survival = Survival::isActive();

	// Battery events wake us up early (e.g. charger plugged in); otherwise check every few seconds
	EventQueue queue(4);
	Events::listen(Facility::Battery, &queue);

	bool timing = false;
	uint64_t since = 0;

	while(true){
		Event evt;
		if(queue.get(evt, pdMS_TO_TICKS(CheckIntervalMs))){
			free(evt.data);
		}

		if(battery->isShutdown()) continue;

		const bool unplugged = battery->getChargingState() == Battery::ChargingState::Unplugged;
		const uint8_t perc = battery->getPerc();
		const uint64_t now = (uint64_t) (esp_timer_get_time() / 1000);

		if(survival){
			if(!unplugged){
				Survival::leave();
			}

			if(perc <= Survival::ShutdownPerc){
				if(!timing){
					timing = true;
					since = now;
				}else if(now - since >= ShutdownDebounceMs){
					ESP_LOGW(TAG, "Battery at %u%%, powering off", (unsigned) perc);
					Events::unlisten(&queue);
					battery->setShutdown(true); // stops Battery's own critical handling from running too
					shutdown();
					vTaskDelete(nullptr);
				}
			}else{
				timing = false;
			}
		}else{
			if(unplugged && perc < Survival::EnterPerc){
				if(!timing){
					timing = true;
					since = now;
				}else if(now - since >= EnterDebounceMs){
					Survival::enter();
				}
			}else{
				timing = false;
			}
		}
	}
}

void Survival::startMonitor(Battery* battery){
	if(battery == nullptr) return;
	xTaskCreate(monitorTask, "Survival", 3 * 1024, battery, 3, nullptr);
}
