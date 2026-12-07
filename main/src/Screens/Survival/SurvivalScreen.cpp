#include "SurvivalScreen.h"
#include "LV_Interface/InputLVGL.h"
#include "Util/Services.h"
#include "Services/Time.h"
#include "Services/SleepMan.h"
#include "Devices/Battery.h"
#include <esp_timer.h>
#include <ctime>

static constexpr uint64_t CheckIntervalMs = 1000;

static uint64_t nowMs(){
	return (uint64_t) (esp_timer_get_time() / 1000);
}

SurvivalScreen::SurvivalScreen() : LVScreen(){}

void SurvivalScreen::onStart(){
	lv_indev_wait_release(InputLVGL::getInstance()->getIndev());

	lv_obj_set_style_bg_color(obj, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);

	timeLabel = lv_label_create(obj);
	lv_obj_set_style_text_color(timeLabel, lv_color_hex(0xCDD6F4), 0);
#if LV_FONT_MONTSERRAT_28
	lv_obj_set_style_text_font(timeLabel, &lv_font_montserrat_28, 0);
#endif
	lv_obj_align(timeLabel, LV_ALIGN_CENTER, 0, -12);

	infoLabel = lv_label_create(obj);
	lv_obj_set_style_text_color(infoLabel, lv_color_hex(0xF9E2AF), 0);
	lv_obj_align(infoLabel, LV_ALIGN_BOTTOM_MID, 0, -24);

	lv_obj_t* hint = lv_label_create(obj);
	lv_label_set_text(hint, "Charge to exit");
	lv_obj_set_style_text_color(hint, lv_color_hex(0x6C7086), 0);
	lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -6);

	// Alt puts the screen to sleep, and it also sleeps on its own after the normal timeout
	auto sleepMan = (SleepMan*) Services.get(Service::Sleep);
	if(sleepMan){
		sleepMan->enAltLock(true);
		sleepMan->enAutoSleep(true);
	}

	update(true);
}

void SurvivalScreen::loop(){
	const uint64_t now = nowMs();
	if(now - lastCheckMs < CheckIntervalMs) return;
	lastCheckMs = now;
	update(false);
}

void SurvivalScreen::update(bool force){
	// Only touch the labels when something changed, so the display isn't redrawn every second
	auto ts = (Time*) Services.get(Service::Time);
	if(ts && timeLabel){
		const tm t = ts->getTime();
		const int minute = t.tm_hour * 60 + t.tm_min;
		if(force || minute != lastMinute){
			lastMinute = minute;
			lv_label_set_text_fmt(timeLabel, "%02d:%02d", t.tm_hour, t.tm_min);
		}
	}

	auto battery = (Battery*) Services.get(Service::Battery);
	if(battery && infoLabel){
		const int perc = battery->getPerc();
		if(force || perc != lastPerc){
			lastPerc = perc;
			lv_label_set_text_fmt(infoLabel, "Battery saver %d%%", perc);
		}
	}
}
