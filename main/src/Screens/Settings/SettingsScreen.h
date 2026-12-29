#ifndef CLOCKSTAR_FIRMWARE_SETTINGSSCREEN_H
#define CLOCKSTAR_FIRMWARE_SETTINGSSCREEN_H

#include <vector>
#include "LV_Interface/LVScreen.h"
#include "Settings/Settings.h"
#include "Util/Events.h"
#include "UIElements/StatusBar.h"
#include "Services/BacklightBrightness.h"
#include "Services/ChirpSystem.h"
#include "Devices/IMU.h"
#include "LV_Interface/LVModal.h"
#include "TimePickerModal.h"

class SettingsScreen : public LVScreen {
public:
	SettingsScreen();

private:
	virtual void onStarting() override;
	virtual void onStart() override;
	virtual void onStop() override;
	virtual void loop() override;
	virtual void updateVisuals() override;

	void buildUI();

	// Pages: the category menu plus one page per settings group.
	// Category pages must stay in the same order as the buttons on the menu page.
	enum Page : uint8_t {
		Menu = 0,
		General,
		Display,
		SoundLights,
		Motion,
		BatteryPage,
		About,
		Storage, // opened from the General page, so it comes after the menu categories
		PageCount
	};

	lv_obj_t* createPage();
	void addCategoryButton(const char* name, Page page);
	void addBackButton(Page page, Page target = Menu);
	lv_obj_t* addInfoLabel(Page page);
	void refreshAbout();
	void refreshStorage();

	// Battery page
	void decorateSliderRows();
	void resetSliderRows();
	void createBatteryGraph();
	void updateBatteryGraph();
	void updateBattery();
	void setLowPower(bool enabled);
	void showPage(Page page);
	void layoutPage(lv_obj_t* page, Theme theme);

	Settings& settings;
	BacklightBrightness& backlight;
	ChirpSystem& audio;
	IMU& imu;
	Time& ts;

	lv_obj_t* bg = nullptr;
	lv_obj_t* pages[PageCount] = { nullptr };
	Page currentPage = Menu;
	Page pendingPage = PageCount; // PageCount = no page change pending

	std::vector<class LabelElement*> navLabels; // category, back and "Save and Exit" buttons

	class PickerElement* themePicker = nullptr;
	PickerElement* dateFormatPicker = nullptr;
	LabelElement* manualTime = nullptr;
	class BoolElement* audioSwitch = nullptr;
	class SliderElement* brightnessSlider = nullptr;
	BoolElement* ledSwitch = nullptr;
	StatusBar* statusBar = nullptr;
	class DiscreteSliderElement* sleepSlider = nullptr;
	BoolElement* motionSwitch = nullptr;
	BoolElement* rotationSwitch = nullptr;
	BoolElement* timeFormatSwitch = nullptr;
	LabelElement* loadingText = nullptr;

	LabelElement* storageButton = nullptr;
	lv_obj_t* aboutNameLabel = nullptr;
	lv_obj_t* aboutVersionLabel = nullptr;
	static constexpr uint8_t StorageRows = 4;
	lv_obj_t* storageLabels[StorageRows] = { nullptr };
	uint32_t shownNameRevision = 0;

	std::vector<lv_obj_t*> sliderRows; // rows whose slider takes the dial; they get the "selected" box

	lv_obj_t* percLabel = nullptr;
	lv_obj_t* timeLabel = nullptr;
	BoolElement* lowPowerSwitch = nullptr;
	LabelElement* deepSleepButton = nullptr;
	lv_obj_t* graphContainer = nullptr;
	static constexpr uint8_t GraphBars = 12;
	lv_obj_t* graphBars[GraphBars] = { nullptr };
	uint8_t shownBars[GraphBars] = { 0 };   // what each bar currently shows, so only changed bars are redrawn
	uint64_t lastBatteryUpdateMs = 0;

	bool shouldTransition = false;

	TimePickerModal* timePickerModal = nullptr;

	static constexpr uint8_t TopPadding = 13;

	EventQueue queue;
	Theme oldTheme = Theme::Default;
};


#endif //CLOCKSTAR_FIRMWARE_SETTINGSSCREEN_H
