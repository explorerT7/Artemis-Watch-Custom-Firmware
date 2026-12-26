#include "ConMan.h"
#include <cstring>
#include <esp_log.h>
#include <esp_timer.h>

static const char* TAG = "BLE::ConMan";

ConManager ConMan;

void ConManager::confDone(bool success){
	std::lock_guard lock(mut);
	conConf.confDone(success);
}

void ConManager::start(){
	std::lock_guard lock(mut);
	started = true;
	if(quiet) return;
	startAdv();
}

void ConManager::connect(const esp_bd_addr_t addr){
	std::lock_guard lock(mut);
	// Bluedroid implicitly stops advertising on a connection and does not always fire
	// ADV_STOP_COMPLETE_EVT for it. Sync the host-side hint here so the startAdv() /
	// stopAdv() short-circuits below match the real radio state.
	advertising = false;

	connected = true;
	memcpy(current, addr, 6);

	// Start fast so the central can finish service discovery; relaxed after BoostTimeUs
	linkBoost = true;
	armBoostTimer();
	setCon();

	stopAdv();
}

void ConManager::disconnect(){
	std::lock_guard lock(mut);
	connected = false;
	linkBoost = false;
	if(boostTimer != nullptr){
		esp_timer_stop(boostTimer);
	}
	conConf.reset();
	if(quiet){
		// Low power mode: don't advertise again until it's turned off
		stopAdv();
	}else{
		startAdv();
	}
}

void ConManager::goLowPow(){
	std::lock_guard lock(mut);
	lowPow = true;
	if(connected){
		setCon();
	}else if(!quiet){
		startAdv();
	}
}

void ConManager::goHiPow(){
	std::lock_guard lock(mut);
	lowPow = false;
	if(connected){
		setCon();
	}else if(!quiet){
		startAdv();
	}
}

void ConManager::setQuiet(bool quiet){
	std::lock_guard lock(mut);
	this->quiet = quiet;
	if(connected) return; // keep the link; disconnect() applies the quiet state

	if(quiet){
		stopAdv();
	}else if(started){
		startAdv();
	}
}

void ConManager::startAdv(){
	wantAdv = true;
	if(advertising) return;
	auto err = esp_ble_gap_start_advertising((esp_ble_adv_params_t*) (lowPow ? &AdvLowPow : &AdvHiPow));
	if(err != ESP_OK){
		ESP_LOGW(TAG, "esp_ble_gap_start_advertising failed: 0x%x", err);
	}
}

void ConManager::stopAdv(){
	wantAdv = false;
	if(!advertising) return;
	auto err = esp_ble_gap_stop_advertising();
	if(err != ESP_OK){
		ESP_LOGW(TAG, "esp_ble_gap_stop_advertising failed: 0x%x", err);
	}
}

void ConManager::onAdvStartComplete(bool success){
	std::lock_guard lock(mut);
	if(!success){
		advertising = false;
		// Honest divergence: GAP rejected our start. Don't auto-retry here — the caller's next
		// state change (next connect/disconnect/goLowPow/goHiPow) will issue another start.
		return;
	}
	advertising = true;

	// If our intent has flipped to "stop" between issuing the start and the event arriving,
	// pull the trigger now to converge.
	if(!wantAdv){
		auto err = esp_ble_gap_stop_advertising();
		if(err != ESP_OK){
			ESP_LOGW(TAG, "esp_ble_gap_stop_advertising failed: 0x%x", err);
		}
	}
}

void ConManager::onAdvStopComplete(bool success){
	std::lock_guard lock(mut);
	if(success){
		advertising = false;
	}

	// If our intent flipped to "start" between issuing the stop and the event arriving, resync.
	if(wantAdv && !advertising){
		startAdv();
	}
}

void ConManager::setCon(){
	/* For the IOS system, please reference the apple official documents about the ble connection parameters restrictions. */
	esp_ble_conn_update_params_t params = {};
	const bool slow = lowPow && !linkBoost;
	memcpy(&params, slow ? &ConLowPow : &ConHiPow, sizeof(esp_ble_conn_update_params_t));
	memcpy(params.bda, current, 6);
	conConf.conf(params);
}

void ConManager::armBoostTimer(){
	// Created lazily: ConMan is a global, so esp_timer may not be ready at construction time
	if(boostTimer == nullptr){
		esp_timer_create_args_t args = {};
		args.callback = [](void* arg){ static_cast<ConManager*>(arg)->endBoost(); };
		args.arg = this;
		args.dispatch_method = ESP_TIMER_TASK;
		args.name = "conBoost";

		if(esp_timer_create(&args, &boostTimer) != ESP_OK){
			ESP_LOGW(TAG, "Failed creating boost timer");
			boostTimer = nullptr;
			linkBoost = false;
			return;
		}
	}

	esp_timer_stop(boostTimer); // no-op (error) if not running
	esp_timer_start_once(boostTimer, BoostTimeUs);
}

void ConManager::endBoost(){
	std::lock_guard lock(mut);
	if(!linkBoost) return;
	linkBoost = false;

	if(connected){
		setCon();
	}
}
