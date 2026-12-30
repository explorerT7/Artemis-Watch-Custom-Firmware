#include "WatchInfoService.h"
#include "WatchInfo.h"
#include "WatchStatus.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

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
		handleWrite(std::string((const char*) msg->data.data(), msg->data.size()));
	}

	if(subscribed.exchange(false)){
		sendLegacyInfo();
	}
}

void WatchInfoService::handleWrite(std::string text){
	// Some clients pad with a terminating NUL
	const size_t nul = text.find('\0');
	if(nul != std::string::npos){
		text.resize(nul);
	}

	// A leading newline is harmless (the USB side sends one to keep commands on their own line)
	const size_t firstChar = text.find_first_not_of("\r\n");
	if(firstChar != std::string::npos){
		text.erase(0, firstChar);
	}

	// Command lines: "@WATCH <command>", one or more per write
	if(text.rfind("@WATCH ", 0) == 0){
		size_t start = 0;
		while(start < text.size()){
			size_t end = text.find('\n', start);
			if(end == std::string::npos) end = text.size();

			std::string line = text.substr(start, end - start);
			if(!line.empty() && line.back() == '\r') line.pop_back();
			if(!line.empty()) handleCommand(line);

			start = end + 1;
		}
		return;
	}

	// Anything else is the old format: plain text is the new name
	if(WatchInfo::setName(text)){
		ESP_LOGI(TAG, "Name changed to \"%s\"", WatchInfo::getName().c_str());
	}else{
		ESP_LOGW(TAG, "Refused name (%u bytes)", (unsigned) text.size());
	}
	sendLegacyInfo();
}

void WatchInfoService::handleCommand(const std::string& line){
	static const std::string Marker = "@WATCH ";
	if(line.rfind(Marker, 0) != 0) return;
	const std::string cmd = line.substr(Marker.size());

	if(cmd == "GET"){
		sendLine(std::string("@WATCH INFO ") + WatchInfo::FirmwareVersion + " " + WatchInfo::getName());
	}else if(cmd == "STATUS"){
		sendLine("@WATCH STATUS " + WatchStatus::json());
	}else if(cmd.rfind("SET ", 0) == 0){
		if(WatchInfo::setName(cmd.substr(4))){
			ESP_LOGI(TAG, "Name changed to \"%s\"", WatchInfo::getName().c_str());
		}else{
			ESP_LOGW(TAG, "Refused name");
			sendLine("@WATCH ERR");
		}
		// The app compares this with what it asked for
		sendLine(std::string("@WATCH INFO ") + WatchInfo::FirmwareVersion + " " + WatchInfo::getName());
	}else{
		ESP_LOGW(TAG, "Unknown command \"%s\"", cmd.c_str());
		sendLine("@WATCH ERR");
	}
}

// The old reply: "<version>\n<name>", which the browser rename page reads
void WatchInfoService::sendLegacyInfo(){
	const std::string info = std::string(WatchInfo::FirmwareVersion) + "\n" + WatchInfo::getName();
	chr->sendNotif((const uint8_t*) info.data(), info.size());
}

// Sends one reply line. A notification can only carry (MTU - 3) bytes, and 20 is always safe
// (the minimum MTU is 23), so longer lines are cut into 20-byte pieces. The leading newline
// keeps a reply from sticking to the end of an older message that had no newline.
void WatchInfoService::sendLine(const std::string& text){
	static constexpr size_t Chunk = 20;
	const std::string out = "\n" + text + "\n";

	for(size_t offset = 0; offset < out.size(); offset += Chunk){
		const size_t length = std::min(Chunk, out.size() - offset);
		chr->sendNotif((const uint8_t*) out.data() + offset, length);

		if(offset + length < out.size()){
			vTaskDelay(pdMS_TO_TICKS(10)); // don't flood the Bluetooth stack's queue
		}
	}
}
