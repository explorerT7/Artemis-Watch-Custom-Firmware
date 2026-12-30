#ifndef ARTEMIS_FIRMWARE_WATCHINFOSERVICE_H
#define ARTEMIS_FIRMWARE_WATCHINFOSERVICE_H

#include <atomic>
#include <memory>
#include <string>
#include "BLE/Server.h"
#include "Util/Threaded.h"

// Lets a phone, computer or browser talk to the watch over Bluetooth: ask for its name, firmware
// version, battery and storage, and change its name. See WatchLink-Protocol.md for the full spec.
//
// One custom service with a single characteristic (WRITE + NOTIFY):
//   app -> watch (write):   a command line, e.g. "@WATCH STATUS"
//   watch -> app (notify):  reply lines, e.g. "@WATCH STATUS {...json...}"
// Replies are cut into 20-byte notifications, so the app joins them and splits on newlines.
//
// The older format still works for the browser rename page: writing plain text sets the name, and
// the watch notifies "<version>\n<name>" when the app subscribes and after each such write.
//
// MUST be constructed before BLE::Server::start(), because the server only
// creates the services that exist at that moment.
class WatchInfoService : private Threaded {
public:
	explicit WatchInfoService(BLE::Server* server);
	virtual ~WatchInfoService();

private:
	void loop() override;
	void handleWrite(std::string text);
	void handleCommand(const std::string& line);
	void sendLegacyInfo();
	void sendLine(const std::string& text);

	BLE::Server* server;
	std::shared_ptr<BLE::Server::Service> service;
	std::shared_ptr<BLE::Server::Char> chr;

	// Set from the BLE task when the app enables notifications
	std::atomic_bool subscribed = false;
};

#endif //ARTEMIS_FIRMWARE_WATCHINFOSERVICE_H
