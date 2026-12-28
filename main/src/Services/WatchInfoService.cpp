#include "WatchInfoService.h"
#include "WatchInfo.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <esp_log.h>

static const char* TAG = "WatchInfoService";

// 128-bit UUIDs, stored little-endian as Bluedroid expects.
// Service: 5a1b0010-7f3c-4a5e-9d2b-3c8e6f1a0b01
// Char:    5a1b0011-7f3c-4a5e-9d2b-3c8e6f1a0b01
static constexpr uint8_t ServiceUuid[16] = {
		0x01, 0x0b, 0x1a, 0x6f, 0x8e, 0x3c, 0x2b, 0x9d, 0x5e, 0x4a, 0x3c, 0x7f, 0x10, 0x00, 0x1b, 0x5a
};
static constexpr uint8_t CharUuid[16] = {
		0x01, 0x0b, 0x1a, 0x6f, 0x8e, 0x3c, 0x2b, 0x9d, 0x5e, 0x4a, 0x3c, 0x7f, 0x11, 0x00, 0x1b, 0x5a
};

static esp_bt_uuid_t makeUuid(const uint8_t* bytes){
	esp_bt_uuid_t uuid;
	memset(&uuid, 0, sizeof(uuid));
	uuid.len = ESP_UUID_LEN_128;
	memcpy(uuid.uuid.uuid128, bytes, 16);
	return uuid;
}

WatchInfoService::WatchInfoService(BLE::Server* server) : Threaded("WatchInfoSvc", 3 * 1024), server(server){
	service = server->addService(makeUuid(ServiceUuid));

	// WRITE and WRITE_NR so the browser can use either kind of write
	chr = service->addChar(makeUuid(CharUuid), (esp_gatt_char_prop_t) (ESP_GATT_CHAR_PROP_BIT_NOTIFY |
																	   ESP_GATT_CHAR_PROP_BIT_WRITE |
																	   ESP_GATT_CHAR_PROP_BIT_WRITE_NR));

	// Browser enabled notifications -> send the current info
	chr->setNotifRegCb([this](const esp_bd_addr_t){
		subscribed = true;
	});

	start();

	printf("WatchInfoService: service + characteristic registered\n");
}

WatchInfoService::~WatchInfoService(){
	stop(0);
}

void WatchInfoService::loop(){
	// Wakes up on a write, or after 500 ms to check the subscribe flag
	auto msg = chr->getNextWrite(pdMS_TO_TICKS(500));
	if(msg){
		std::string name((const char*) msg->data.data(), msg->data.size());

		// Some clients pad with a terminating NUL
		const size_t nul = name.find('\0');
		if(nul != std::string::npos){
			name.resize(nul);
		}

		if(WatchInfo::setName(name)){
			ESP_LOGI(TAG, "Name changed to \"%s\"", WatchInfo::getName().c_str());
		}else{
			ESP_LOGW(TAG, "Refused name (%u bytes)", (unsigned) name.size());
		}

		// Either way, tell the browser what the name is now
		sendInfo();
	}

	if(subscribed.exchange(false)){
		sendInfo();
	}
}

void WatchInfoService::sendInfo(){
	const std::string info = std::string(WatchInfo::FirmwareVersion) + "\n" + WatchInfo::getName();
	chr->sendNotif((const uint8_t*) info.data(), info.size());
}
