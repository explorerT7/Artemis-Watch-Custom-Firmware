#ifndef ARTEMIS_FIRMWARE_WATCHINFO_H
#define ARTEMIS_FIRMWARE_WATCHINFO_H

#include <cstdint>
#include <string>

// The watch's name and firmware version.
// The name is kept in NVS (its own "watch" namespace), so it doesn't touch SettingsStruct.
namespace WatchInfo {

	static constexpr const char* FirmwareVersion = "1.0.0";
	static constexpr const char* DefaultName = "Artemis Watch";
	static constexpr size_t MaxNameLength = 20;

	// Current name. Safe to call from any task.
	std::string getName();

	// Trims the name and stores it. Returns false (and changes nothing) if it isn't
	// 1-MaxNameLength printable ASCII characters. Safe to call from any task.
	bool setName(std::string name);

	inline bool isValidName(const std::string& name){
		if(name.empty() || name.size() > MaxNameLength) return false;
		if(name.rfind("@WATCH", 0) == 0) return false; // that's the start of every command line
		for(char c : name){
			if(c < 0x20 || c > 0x7E) return false;
		}
		return true;
	}

	// Goes up by one every time the name changes, so a screen can tell when to redraw
	uint32_t revision();

}

#endif //ARTEMIS_FIRMWARE_WATCHINFO_H
