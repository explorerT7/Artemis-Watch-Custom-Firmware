#ifndef ARTEMIS_FIRMWARE_SURVIVAL_H
#define ARTEMIS_FIRMWARE_SURVIVAL_H

#include <cstdint>
#include "Devices/Battery.h"

// Battery survival mode.
//
// When the battery drops below EnterPerc while unplugged, the watch reboots into a
// minimal mode: no Bluetooth/WiFi, IMU off, CPU at CpuMhz, dim screen, clock only.
// It stays there across reboots until the charger is plugged in, which reboots it
// back to normal. At ShutdownPerc it powers off.
//
// The "in survival" flag lives in RTC memory, so it survives esp_restart() but is
// cleared by a full power cut.
namespace Survival {

	static constexpr uint8_t EnterPerc = 15;   // enter when below this, unplugged
	static constexpr uint8_t ShutdownPerc = 3; // power off at or below this
	static constexpr uint8_t Brightness = 20;  // screen brightness cap in survival
	static constexpr int CpuMhz = 80;

	// True if this boot is a survival boot. Call early in init().
	bool isActive();

	// Set the flag and reboot into survival mode
	[[noreturn]] void enter();

	// Clear the flag and reboot into normal mode
	[[noreturn]] void leave();

	// Lower the CPU clock. Needs CONFIG_PM_ENABLE, otherwise only logs a warning.
	void applyCpuLimit();

	// Starts the background watcher. In normal mode it enters survival when the
	// battery stays low; in survival mode it leaves on charger plug-in and powers
	// off at ShutdownPerc.
	void startMonitor(Battery* battery);

}

#endif //ARTEMIS_FIRMWARE_SURVIVAL_H
