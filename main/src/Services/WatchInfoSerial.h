#ifndef ARTEMIS_FIRMWARE_WATCHINFOSERIAL_H
#define ARTEMIS_FIRMWARE_WATCHINFOSERIAL_H

#include <string>
#include "Util/Threaded.h"

// Same job as WatchInfoService, but over the USB cable (the console port), for browsers
// using Web Serial. Text lines, one command per line; anything that doesn't contain
// "@WATCH " is ignored, since the debug log shares the same port.
//
//   browser -> watch:  "@WATCH GET"          ask for the info
//                      "@WATCH SET <name>"   change the name
//   watch -> browser:  "@WATCH INFO <version> <name>"
//                      "@WATCH ERR"          sent first if a SET was refused
//
// Works when the console is the USB Serial/JTAG port or a UART (sdkconfig
// CONFIG_ESP_CONSOLE_*). With any other console it logs a warning and does nothing.
class WatchInfoSerial : private Threaded {
public:
	WatchInfoSerial();
	virtual ~WatchInfoSerial();

private:
	void loop() override;
	void handleLine(const std::string& line);
	void sendInfo();
	void sendLine(const std::string& text);

	static constexpr size_t MaxLineLength = 96;
	std::string line;
	bool discarding = false; // line was too long, skip until the next newline
};

#endif //ARTEMIS_FIRMWARE_WATCHINFOSERIAL_H
