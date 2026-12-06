#ifndef ARTEMIS_FIRMWARE_BATTERYTELEMETRY_H
#define ARTEMIS_FIRMWARE_BATTERYTELEMETRY_H

#include <atomic>
#include <cstdint>
#include <memory>
#include "BLE/Server.h"
#include "Devices/Battery.h"
#include "Util/Threaded.h"
#include "Util/Events.h"

// Exposes battery info to a browser (Web Bluetooth) through the existing BLE::Server.
//
// Adds one custom service with a single NOTIFY characteristic. Payload (4 bytes):
//   [0] format version (currently 1)
//   [1] battery percentage, 0-100
//   [2] Battery::Level      (0 Critical, 1 VeryLow, 2 Low, 3 Mid, 4 Full)
//   [3] Battery::ChargingState (0 Unplugged, 1 Charging, 2 Full)
//
// MUST be constructed before BLE::Server::start(), because the server only
// creates the services that exist at that moment.
class BatteryTelemetry : private Threaded {
public:
	static constexpr uint8_t FormatVersion = 1;

	BatteryTelemetry(BLE::Server* server, Battery* battery);
	virtual ~BatteryTelemetry();

private:
	void loop() override;
	void sendUpdate();

	BLE::Server* server;
	Battery* battery;

	std::shared_ptr<BLE::Server::Service> service;
	std::shared_ptr<BLE::Server::Char> chr;

	EventQueue queue;

	// Set from the BLE task when the browser enables notifications
	std::atomic_bool subscribed = false;

	TickType_t lastSend = 0;
	static constexpr uint32_t SendIntervalMs = 5000;
};

#endif //ARTEMIS_FIRMWARE_BATTERYTELEMETRY_H
