#ifndef ARTEMIS_FIRMWARE_WATCHINFOSERVICE_H
#define ARTEMIS_FIRMWARE_WATCHINFOSERVICE_H

#include <atomic>
#include <memory>
#include "BLE/Server.h"
#include "Util/Threaded.h"

// Lets a browser (Web Bluetooth) read the watch's firmware version and name, and change the name.
//
// One custom service with a single characteristic (WRITE + NOTIFY):
//   watch -> browser (notify): UTF-8 text "<version>\n<name>", sent when the browser
//                              subscribes and again after every write
//   browser -> watch (write):  the new name as UTF-8 text (1-20 printable ASCII characters)
// If the new name is refused, the watch just notifies the unchanged info again.
//
// MUST be constructed before BLE::Server::start(), because the server only
// creates the services that exist at that moment.
class WatchInfoService : private Threaded {
public:
	explicit WatchInfoService(BLE::Server* server);
	virtual ~WatchInfoService();

private:
	void loop() override;
	void sendInfo();

	BLE::Server* server;
	std::shared_ptr<BLE::Server::Service> service;
	std::shared_ptr<BLE::Server::Char> chr;

	// Set from the BLE task when the browser enables notifications
	std::atomic_bool subscribed = false;
};

#endif //ARTEMIS_FIRMWARE_WATCHINFOSERVICE_H
