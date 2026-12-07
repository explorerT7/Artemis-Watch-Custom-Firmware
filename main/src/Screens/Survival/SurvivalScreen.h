#ifndef ARTEMIS_FIRMWARE_SURVIVALSCREEN_H
#define ARTEMIS_FIRMWARE_SURVIVALSCREEN_H

#include "LV_Interface/LVScreen.h"
#include <cstdint>

// Minimal clock shown in battery survival mode: time, battery %, and how to exit.
class SurvivalScreen : public LVScreen {
public:
	SurvivalScreen();
	~SurvivalScreen() override = default;

private:
	void onStart() override;
	void loop() override;

	void update(bool force);

	lv_obj_t* timeLabel = nullptr;
	lv_obj_t* infoLabel = nullptr;

	uint64_t lastCheckMs = 0;
	int lastMinute = -1;
	int lastPerc = -1;
};

#endif //ARTEMIS_FIRMWARE_SURVIVALSCREEN_H
