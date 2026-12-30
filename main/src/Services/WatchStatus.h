#ifndef ARTEMIS_FIRMWARE_WATCHSTATUS_H
#define ARTEMIS_FIRMWARE_WATCHSTATUS_H

#include <string>

// Everything an app can ask the watch about itself, as one line of JSON (no newlines in it).
// Used by both the Bluetooth service and the USB serial service, so they always agree.
//
// {"v":1,"name":"Artemis Watch","fw":"0.0.1",
//  "battery":{"state":"unplugged","percent":58,"voltage_mv":3950},
//  "storage":{"files_total":819200,"files_used":307200,"settings_used_percent":7,"flash_total":4194304}}
//
// Anything the watch can't know is null: while plugged in the battery percentage and voltage are
// null (the battery management chip reports a meaningless 100% while charging), and "files_used"
// is null if the file system isn't mounted. All sizes are bytes.
namespace WatchStatus {

	static constexpr int Version = 1; // the "v" field; goes up if a field is ever removed or changes meaning

	std::string json();

}

#endif //ARTEMIS_FIRMWARE_WATCHSTATUS_H
