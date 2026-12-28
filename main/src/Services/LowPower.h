#ifndef ARTEMIS_FIRMWARE_LOWPOWER_H
#define ARTEMIS_FIRMWARE_LOWPOWER_H

namespace LowPower {

	// Call first thing in init(): lets go of the pin holds that deep sleep leaves behind,
	// otherwise the backlight stays off after waking.
	void onBoot();

	// True if low power mode has been switched on since boot.
	bool isActive();

	// Switches the hardware side of low power mode: IMU off, WiFi stopped, Bluetooth quiet
	// (no advertising unless a client is connected) and the CPU slowed to 80 MHz.
	// The screen brightness and tilt-to-wake setting are the Settings screen's job.
	void apply(bool enabled);

	// Turns the watch off until the select button is pressed. Returns only if it can't:
	// the select button isn't a pin that can wake the chip.
	void deepSleep();

}

#endif //ARTEMIS_FIRMWARE_LOWPOWER_H
