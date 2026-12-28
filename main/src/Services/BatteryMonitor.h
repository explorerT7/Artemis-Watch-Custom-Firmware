#ifndef ARTEMIS_FIRMWARE_BATTERYMONITOR_H
#define ARTEMIS_FIRMWARE_BATTERYMONITOR_H

#include <cstdint>
#include "Devices/Battery.h"

// Turns Battery readings into what the Battery page shows: the level text, a time
// estimate that comes from the measured drain rate, and a 12-bar history graph.
//
// All state is kept here (not in a screen), so the history and the measured rate
// survive leaving and re-opening Settings. It does not survive a reboot.
// Call update() from one thread only (the UI thread).
namespace BatteryMonitor {

	static constexpr uint8_t GraphSamples = 12;
	static constexpr uint8_t NoSample = 0xFF;       // no real reading for this slot: draw nothing
	static constexpr uint8_t ChargingSample = 0xFE; // plugged in: the level is unknown (the BMS says 100%)

	// Take a reading and refresh the texts and history. Call about once a second and on battery events.
	void update(Battery* battery);

	// "Battery: 58% (3.95V)", "Battery: charging", ...
	const char* percText();

	// "Left ~3h 20m (-12.3%/h)", "Measuring drain...", "Fully charged", ...
	const char* timeText();

	// GraphSamples entries, oldest first. Each is 0-100, NoSample or ChargingSample.
	const uint8_t* history();

}

#endif //ARTEMIS_FIRMWARE_BATTERYMONITOR_H
