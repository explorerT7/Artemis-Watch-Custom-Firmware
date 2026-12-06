#include "BatteryTelemetry.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

// 128-bit UUIDs, stored little-endian as Bluedroid expects.
// Service: 5a1b0001-7f3c-4a5e-9d2b-3c8e6f1a0b01
// Char:    5a1b0002-7f3c-4a5e-9d2b-3c8e6f1a0b01
static constexpr uint8_t ServiceUuid[16] = {
		0x01, 0x0b, 0x1a, 0x6f, 0x8e, 0x3c, 0x2b, 0x9d, 0x5e, 0x4a, 0x3c, 0x7f, 0x01, 0x00, 0x1b, 0x5a
};
static constexpr uint8_t CharUuid[16] = {
		0x01, 0x0b, 0x1a, 0x6f, 0x8e, 0x3c, 0x2b, 0x9d, 0x5e, 0x4a, 0x3c, 0x7f, 0x02, 0x00, 0x1b, 0x5a
};

static esp_bt_uuid_t makeUuid(const uint8_t* bytes){
	esp_bt_uuid_t uuid;
	memset(&uuid, 0, sizeof(uuid));
	uuid.len = ESP_UUID_LEN_128;
	memcpy(uuid.uuid.uuid128, bytes, 16);
	return uuid;
}

BatteryTelemetry::BatteryTelemetry(BLE::Server* server, Battery* battery)
		: Threaded("BatTelemetry", 3 * 1024), server(server), battery(battery), queue(4){

	service = server->addService(makeUuid(ServiceUuid));

	// NOTIFY only. BLE::Server::Char::onRead() doesn't answer read requests,
	// so a READ property would make the browser's read time out.
	chr = service->addChar(makeUuid(CharUuid), ESP_GATT_CHAR_PROP_BIT_NOTIFY);

	// Called when the browser enables notifications -> push a value right away
	chr->setNotifRegCb([this](const esp_bd_addr_t){
		printf("BatteryTelemetry: browser subscribed\n");
		subscribed = true;
	});

	// Debug: shows up in the monitor even if ESP_LOG levels hide everything else
	server->addOnConnectCb([](const esp_bd_addr_t){
		printf("BatteryTelemetry: BLE client connected\n");
	});

	Events::listen(Facility::Battery, &queue);

	start();

	printf("BatteryTelemetry: service + characteristic registered\n");
}

BatteryTelemetry::~BatteryTelemetry(){
	Events::unlisten(&queue);
	stop(0);
}

void BatteryTelemetry::loop(){
	bool send = false;

	// Wake up on battery events (level / charging changes), or after 500 ms to
	// check the subscribe flag and the periodic timer.
	Event evt;
	if(queue.get(evt, pdMS_TO_TICKS(500))){
		if(evt.facility == Facility::Battery){
			send = true;
		}
		free(evt.data);
	}

	if(subscribed.exchange(false)){
		send = true;
	}

	const TickType_t now = xTaskGetTickCount();
	if((now - lastSend) >= pdMS_TO_TICKS(SendIntervalMs)){
		send = true;
	}

	if(send){
		lastSend = now;
		sendUpdate();
	}
}

void BatteryTelemetry::sendUpdate(){
	if(battery == nullptr) return;

	const uint8_t payload[4] = {
			FormatVersion,
			battery->getPerc(),
			(uint8_t) battery->getLevel(),
			(uint8_t) battery->getChargingState()
	};

	// Silently dropped by BLE::Server if nobody is connected / subscribed
	chr->sendNotif(payload, sizeof(payload));
}
