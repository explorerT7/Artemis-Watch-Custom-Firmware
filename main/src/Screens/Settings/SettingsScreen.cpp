#include "SettingsScreen.h"
#include "Devices/Input.h"
#include "Util/Services.h"
#include "Screens/MainMenu/MainMenu.h"
#include "BoolElement.h"
#include "SliderElement.h"
#include "LabelElement.h"
#include "DiscreteSliderElement.h"
#include "Services/StatusCenter.h"
#include "LV_Interface/LVGL.h"
#include "TimePickerModal.h"
#include "PickerElement.h"
#include "Services/Time.h"
#include "Filepaths.hpp"
#include "LV_Interface/InputLVGL.h"
#include "LV_Interface/FSLVGL.h"
#include "Services/WatchInfo.h"
#include "Services/StorageInfo.h"
#include "Services/BatteryMonitor.h"
#include "Services/LowPower.h"
#include "Devices/Battery.h"
#include <cstdio>
#include <cstring>
#include <esp_timer.h>

// The first line of the text-only pages (About, Storage) sat slightly under the status bar
static constexpr uint8_t InfoPageTopPadding = 3;

// Low power mode dims the screen and turns tilt-to-wake off. What was set before is remembered here,
// so switching it off puts it back, and so the user's real choices are what gets saved to flash.
static constexpr uint8_t LowPowerBrightness = 25;
static constexpr uint8_t FallbackBrightness = 100; // only used if the earlier value was never seen
static bool hasSavedPrefs = false;
static uint8_t savedBrightness = 0;
static bool savedMotion = true;

static constexpr uint64_t BatteryUpdateIntervalMs = 1000;
static constexpr uint8_t UnknownBar = 0xFD; // not a value a bar can have: forces the first draw

SettingsScreen::SettingsScreen() : settings(*(Settings*) Services.get(Service::Settings)), backlight(*(BacklightBrightness*) Services.get(Service::Backlight)),
								   audio(*(ChirpSystem*) Services.get(Service::Audio)), imu(*(IMU*) Services.get(Service::IMU)),
								   ts(*(Time*) Services.get(Service::Time)), queue(4){
	buildUI();
}

void SettingsScreen::loop(){
	Event evt{};
	bool batteryChanged = false;
	while(queue.get(evt, 0)){
		if(evt.facility == Facility::Input){
			auto eventData = (Input::Data*) evt.data;
			if(eventData->btn == Input::Alt && eventData->action == Input::Data::Press){
				if(timePickerModal != nullptr){
					delete timePickerModal;
					timePickerModal = nullptr;
				}else if(currentPage != Menu){
					// Back button: Storage returns to General, everything else to the category list
					pendingPage = (currentPage == Storage) ? General : Menu;
				}else{
					shouldTransition = true;
				}
			}
		}else if(evt.facility == Facility::Battery){
			batteryChanged = true;
		}

		free(evt.data);
	}

	statusBar->loop();

	// Battery numbers: once a second, and right away on a battery event
	const uint64_t nowMs = (uint64_t) (esp_timer_get_time() / 1000);
	if(batteryChanged || nowMs - lastBatteryUpdateMs >= BatteryUpdateIntervalMs){
		lastBatteryUpdateMs = nowMs;
		updateBattery();
	}

	// The name can be changed from a browser while this page is open
	if(currentPage == About && WatchInfo::revision() != shownNameRevision){
		refreshAbout();
	}

	// Page switches are deferred to here so we never rebuild the input group
	// from inside an LVGL click event handler.
	if(pendingPage != PageCount){
		Page page = pendingPage;
		pendingPage = PageCount;
		showPage(page);
	}

	if(shouldTransition){
		transition([](){ return std::make_unique<MainMenu>(); });
		return;
	}
}

void SettingsScreen::onStop(){

	if(timePickerModal != nullptr){
		delete timePickerModal;
		timePickerModal = nullptr;
	}

	auto savedSettings = settings.get();
	savedSettings.notificationSounds = audioSwitch->getValue();
	savedSettings.screenBrightness = brightnessSlider->getValue();
	savedSettings.sleepTime = sleepSlider->getValue();
	savedSettings.ledEnable = ledSwitch->getValue();
	savedSettings.motionDetection = motionSwitch->getValue();
	savedSettings.screenRotate = rotationSwitch->getValue();
	savedSettings.timeFormat24h = timeFormatSwitch->getValue();
	if(LowPower::isActive() && hasSavedPrefs){
		// Low power is only meant to last until it's switched off, so save the user's real
		// brightness and tilt-to-wake choice to flash, and keep the dimmed values in memory only.
		SettingsStruct persisted = savedSettings;
		persisted.screenBrightness = savedBrightness;
		persisted.motionDetection = savedMotion;
		settings.set(persisted);
		settings.store();
		settings.set(savedSettings);
	}else{
		settings.set(savedSettings);
		settings.store();
	}

	backlight.setBrightness(brightnessSlider->getValue());
	// While low power is on the IMU is shut down; leave it alone
	if(!LowPower::isActive()){
		imu.enableTiltDetection(motionSwitch->getValue());
	}
	lvgl->rotateScreen(rotationSwitch->getValue());
	InputLVGL::getInstance()->invertDirections(rotationSwitch->getValue());
	if(!LowPower::isActive()){
		if(rotationSwitch->getValue()){
			imu.setWristPosition(IMU::WatchPosition::FaceUp);
		}else{
			imu.setWristPosition(IMU::WatchPosition::FaceDown);
		}
	}
	//TODO - apply sleep time

	Events::unlisten(&queue);

	auto status = (StatusCenter*) Services.get(Service::Status);
	status->blockAudio(false);
	status->updateLED();

	if(oldTheme != settings.get().themeData.theme){
		for(auto page : pages){
			lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
		}
		lv_obj_clear_flag(*loadingText, LV_OBJ_FLAG_HIDDEN);
		lv_obj_invalidate(*this);
		vTaskDelay(LV_DISP_DEF_REFR_PERIOD);
		lv_timer_handler();

		FSLVGL::unloadCache();
		FSLVGL::loadCache(settings.get().themeData.theme);
	}else{

		lv_obj_invalidate(*this);
		vTaskDelay(LV_DISP_DEF_REFR_PERIOD);
		lv_timer_handler();
	}
}

void SettingsScreen::onStarting(){
	auto sets = settings.get();
	timeFormatSwitch->setValue(sets.timeFormat24h);
	brightnessSlider->setValue(sets.screenBrightness);
	audioSwitch->setValue(sets.notificationSounds);
	ledSwitch->setValue(sets.ledEnable);
	sleepSlider->setValue(sets.sleepTime);
	motionSwitch->setValue(sets.motionDetection);
	rotationSwitch->setValue(sets.screenRotate);
	lowPowerSwitch->setValue(LowPower::isActive());

	// Always open on the category list
	pendingPage = PageCount;
	currentPage = Menu;
	showPage(Menu);
}

void SettingsScreen::onStart(){
	Events::listen(Facility::Input, &queue);
	Events::listen(Facility::Battery, &queue);

	auto status = (StatusCenter*) Services.get(Service::Status);
	status->blockAudio(true);

	oldTheme = settings.get().themeData.theme;
}

void SettingsScreen::layoutPage(lv_obj_t* page, Theme theme){
	const uint8_t offset = TopPadding + (theme == Theme::Theme9 ? 7 : 0);
	lv_obj_set_size(page, 128, 128 - offset);
	lv_obj_set_pos(page, 0, offset);
}

void SettingsScreen::updateVisuals(){
	const Theme theme = settings.get().themeData.theme;

	if(bg != nullptr){
		lv_obj_set_style_bg_img_src(bg, THEMED_FILE(Menu, SettingsBackground, theme), 0);
	}

	for(auto page : pages){
		if(page != nullptr){
			layoutPage(page, theme);
		}
	}

	if(statusBar != nullptr){
		statusBar->updateVisuals();
	}

	for(auto label : navLabels){
		label->updateVisuals();
	}

	if(timeFormatSwitch != nullptr){
		timeFormatSwitch->updateVisuals();
	}

	if(themePicker != nullptr){
		themePicker->updateVisuals();
	}

	if(manualTime != nullptr){
		manualTime->updateVisuals();
	}

	if(audioSwitch != nullptr){
		audioSwitch->updateVisuals();
	}

	if(brightnessSlider != nullptr){
		brightnessSlider->updateVisuals();
	}

	if(ledSwitch != nullptr){
		ledSwitch->updateVisuals();
	}

	if(sleepSlider != nullptr){
		sleepSlider->updateVisuals();
	}

	if(motionSwitch != nullptr){
		motionSwitch->updateVisuals();
	}

	if(rotationSwitch != nullptr){
		rotationSwitch->updateVisuals();
	}

	if(dateFormatPicker != nullptr){
		dateFormatPicker->updateVisuals();
	}

	if(lowPowerSwitch != nullptr){
		lowPowerSwitch->updateVisuals();
	}

	if(graphContainer != nullptr){
		lv_obj_set_style_border_color(graphContainer, settings.get().themeData.primaryColor, 0);
	}

	for(auto row : sliderRows){
		lv_obj_set_style_border_color(row, settings.get().themeData.primaryColor, LV_PART_MAIN);
	}

	if(loadingText != nullptr){
		loadingText->updateVisuals();
	}
}

lv_obj_t* SettingsScreen::createPage(){
	auto page = lv_obj_create(*this);
	layoutPage(page, settings.get().themeData.theme);
	lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(page, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(page, 5, 0);
	lv_obj_set_style_pad_hor(page, 1, 0);
	lv_obj_set_style_pad_bottom(page, 1, 0);
	lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
	return page;
}

void SettingsScreen::addCategoryButton(const char* name, Page page){
	auto button = new LabelElement(pages[Menu], name, [this, page](){
		pendingPage = page;
	}, false, LV_ALIGN_LEFT_MID);
	navLabels.push_back(button);
}

// Looks inside a row for the widget that takes dial input: a slider or a roller.
static lv_obj_t* findInputWidget(lv_obj_t* obj, int depth){
	const uint32_t count = lv_obj_get_child_cnt(obj);
	for(uint32_t i = 0; i < count; ++i){
		lv_obj_t* child = lv_obj_get_child(obj, i);
		if(lv_obj_check_type(child, &lv_slider_class) || lv_obj_check_type(child, &lv_roller_class)){
			return child;
		}
		if(depth > 0){
			lv_obj_t* found = findInputWidget(child, depth - 1);
			if(found != nullptr) return found;
		}
	}
	return nullptr;
}

// The part of a row that takes encoder input. Usually that's the row itself, but the sliders and
// pickers keep a slider or roller inside the row, and that inner widget is what has to be in the
// input group to be turned. With only the row in the group, pressing it starts "scroll this
// object" mode, which does nothing and leaves the dial stuck.
static lv_obj_t* focusTarget(lv_obj_t* row){
	lv_obj_t* inner = findInputWidget(row, 2);
	return inner != nullptr ? inner : row;
}

// ---- The "selected" box around a slider row ----
// The dial controls the slider inside the row, so the row itself never has focus and its box would
// never show. These copy the slider's state to the row: the box is there while the slider is
// focused, stays while it's being adjusted, and blinks then (like the theme picker's box).

static void blinkRow(void* var, int32_t value){
	lv_obj_t* row = (lv_obj_t*) var;
	lv_obj_set_style_border_opa(row, (lv_opa_t) value, LV_STATE_EDITED);
	lv_obj_invalidate(row);
}

static void startBlink(lv_obj_t* row){
	lv_anim_t anim;
	lv_anim_init(&anim);
	lv_anim_set_var(&anim, row);
	lv_anim_set_exec_cb(&anim, blinkRow);
	lv_anim_set_values(&anim, LV_OPA_0, LV_OPA_100);
	lv_anim_set_time(&anim, 350);
	lv_anim_set_playback_time(&anim, 350);
	lv_anim_set_path_cb(&anim, lv_anim_path_step);
	lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
	lv_anim_start(&anim);
}

static void syncRowState(lv_obj_t* row, lv_obj_t* slider){
	const lv_state_t state = lv_obj_get_state(slider);

	const bool focused = (state & LV_STATE_FOCUSED) != 0;
	if(focused != lv_obj_has_state(row, LV_STATE_FOCUSED)){
		if(focused) lv_obj_add_state(row, LV_STATE_FOCUSED);
		else lv_obj_clear_state(row, LV_STATE_FOCUSED);
	}

	const bool edited = focused && (state & LV_STATE_EDITED) != 0;
	if(edited != lv_obj_has_state(row, LV_STATE_EDITED)){
		if(edited){
			lv_obj_add_state(row, LV_STATE_EDITED);
			startBlink(row);
		}else{
			lv_anim_del(row, blinkRow);
			lv_obj_clear_state(row, LV_STATE_EDITED);
		}
	}
}

void SettingsScreen::addBackButton(Page page, Page target){
	auto button = new LabelElement(pages[page], "Back", [this, target](){
		pendingPage = target;
	}, false, LV_ALIGN_LEFT_MID);
	navLabels.push_back(button);
}

// Read-only line of text. It's clickable only so the encoder can focus it, which lets
// the page scroll to it; the focus outline shows where you are.
lv_obj_t* SettingsScreen::addInfoLabel(Page page){
	lv_obj_t* label = lv_label_create(pages[page]);
	lv_obj_set_width(label, 120);
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_style_text_color(label, lv_color_white(), 0);
	lv_obj_add_flag(label, LV_OBJ_FLAG_CLICKABLE);
	// A scrollable object that gets pressed puts the dial into scroll mode and it stops moving the
	// focus, so this line must not be scrollable. Pressing it then just does nothing.
	lv_obj_clear_flag(label, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_outline_color(label, lv_color_white(), LV_STATE_FOCUSED);
	lv_obj_set_style_outline_width(label, 1, LV_STATE_FOCUSED);
	lv_obj_set_style_outline_pad(label, 1, LV_STATE_FOCUSED);
	lv_obj_set_style_outline_opa(label, LV_OPA_COVER, LV_STATE_FOCUSED);
	return label;
}

void SettingsScreen::refreshAbout(){
	shownNameRevision = WatchInfo::revision();
	lv_label_set_text_fmt(aboutNameLabel, "Name: %s", WatchInfo::getName().c_str());
	lv_label_set_text_fmt(aboutVersionLabel, "Firmware: %s", WatchInfo::FirmwareVersion);
}

static void formatBytes(char* out, size_t size, uint32_t bytes){
	if(bytes >= 1024 * 1024){
		snprintf(out, size, "%.1f MB", (double) bytes / (1024.0 * 1024.0));
	}else{
		snprintf(out, size, "%lu KB", (unsigned long) (bytes / 1024));
	}
}

void SettingsScreen::refreshStorage(){
	const StorageInfo info = StorageInfo::read();
	char a[16], b[16];

	if(!info.hasFiles){
		lv_label_set_text(storageLabels[0], "Files: no storage partition");
		lv_label_set_text(storageLabels[1], "");
	}else if(info.filesKnown){
		formatBytes(a, sizeof(a), info.filesUsed);
		formatBytes(b, sizeof(b), info.filesTotal);
		lv_label_set_text_fmt(storageLabels[0], "Used: %s of %s", a, b);

		formatBytes(a, sizeof(a), info.filesTotal > info.filesUsed ? info.filesTotal - info.filesUsed : 0);
		lv_label_set_text_fmt(storageLabels[1], "Free: %s", a);
	}else{
		formatBytes(a, sizeof(a), info.filesTotal);
		lv_label_set_text_fmt(storageLabels[0], "Files: %s total", a);
		lv_label_set_text(storageLabels[1], "Used/free unknown");
	}

	if(info.nvsKnown){
		lv_label_set_text_fmt(storageLabels[2], "Settings: %lu%% used", (unsigned long) info.nvsUsedPercent);
	}else{
		lv_label_set_text(storageLabels[2], "Settings: unknown");
	}

	if(info.flashSize > 0){
		formatBytes(a, sizeof(a), info.flashSize);
		lv_label_set_text_fmt(storageLabels[3], "Flash chip: %s", a);
	}else{
		lv_label_set_text(storageLabels[3], "Flash chip: unknown");
	}
}

void SettingsScreen::showPage(Page page){
	const Page previous = currentPage;

	for(auto p : pages){
		lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
	}
	lv_obj_clear_flag(pages[page], LV_OBJ_FLAG_HIDDEN);

	if(page == About) refreshAbout();
	if(page == BatteryPage) updateBattery();
	if(page == Storage) refreshStorage();

	// Only the elements on the visible page should be navigable.
	// Leave edit mode first, so a picker that was being turned doesn't leave the next page in it.
	lv_group_set_editing(inputGroup, false);
	resetSliderRows();
	lv_group_remove_all_objs(inputGroup);
	const uint32_t count = lv_obj_get_child_cnt(pages[page]);
	for(uint32_t i = 0; i < count; ++i){
		lv_group_add_obj(inputGroup, focusTarget(lv_obj_get_child(pages[page], i)));
	}

	lv_obj_scroll_to_y(pages[page], 0, LV_ANIM_OFF);

	// When returning to the menu, keep the cursor on the group we just left
	lv_obj_t* focus = focusTarget(lv_obj_get_child(pages[page], 0));
	if(page == Menu && previous >= General && previous <= About){
		focus = lv_obj_get_child(pages[Menu], previous - 1);
	}else if(page == General && previous == Storage && storageButton != nullptr){
		focus = *storageButton; // back to the "Storage" row we came from
	}
	if(focus != nullptr){
		lv_group_focus_obj(focus);
	}

	currentPage = page;
	lv_obj_invalidate(*this);
}

void SettingsScreen::buildUI(){
	const Theme theme = settings.get().themeData.theme;

	lv_obj_set_size(*this, 128, 128);

	bg = lv_obj_create(*this);
	lv_obj_add_flag(bg, LV_OBJ_FLAG_FLOATING);
	lv_obj_set_size(bg, 128, 128);
	lv_obj_set_pos(bg, 0, 0);
	lv_obj_set_style_bg_color(bg, lv_color_black(), 0);
	lv_obj_set_style_bg_img_src(bg, THEMED_FILE(Menu, SettingsBackground, theme), 0);
	lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);

	for(auto& page : pages){
		page = createPage();
	}

	statusBar = new StatusBar(*this);
	lv_obj_add_flag(*statusBar, LV_OBJ_FLAG_FLOATING);
	lv_obj_set_pos(*statusBar, 0, 0);

	auto startingSettings = settings.get();

	// ---------- Menu page ----------
	// Order must match the Page enum (General, Display, SoundLights, Motion, BatteryPage, About)
	addCategoryButton("General", General);
	addCategoryButton("Display", Display);
	addCategoryButton("Sound & Lights", SoundLights);
	addCategoryButton("Motion", Motion);
	addCategoryButton("Battery", BatteryPage);
	addCategoryButton("About", About);

	auto saveAndExit = new LabelElement(pages[Menu], "Save and Exit", [this](){
		shouldTransition = true;
	}, false, LV_ALIGN_LEFT_MID);
	navLabels.push_back(saveAndExit);

	// ---------- General ----------
	timeFormatSwitch = new BoolElement(pages[General], "24-hour format", [this](bool value){
		auto s = settings.get();
		s.timeFormat24h = value;
		settings.set(s);
		statusBar->set24hFormat(value);
	}, startingSettings.timeFormat24h);

	dateFormatPicker = new PickerElement(pages[General], "Date", (uint16_t) startingSettings.dateFormat,
										 "D.M.Y\nM.D.Y",
										 [this](uint16_t selected){
											 SettingsStruct sett = settings.get();
											 sett.dateFormat = (DateFormat) selected;
											 settings.set(sett);
										 });

	manualTime = new LabelElement(pages[General], "Adjust time/date", [this](){
		timePickerModal = new TimePickerModal(this, ts.getTime(), [this](){
			delete timePickerModal;
			timePickerModal = nullptr;
		});
	}, false, LV_ALIGN_LEFT_MID);

	storageButton = new LabelElement(pages[General], "Storage", [this](){
		pendingPage = Storage;
	}, false, LV_ALIGN_LEFT_MID);
	navLabels.push_back(storageButton);

	addBackButton(General);

	// ---------- Storage (opened from General) ----------
	for(auto& label : storageLabels){
		label = addInfoLabel(Storage);
	}
	addBackButton(Storage, General);
	lv_obj_set_style_pad_top(pages[Storage], InfoPageTopPadding, 0);

	// ---------- Display ----------
	themePicker = new PickerElement(pages[Display], "Theme", (uint16_t) startingSettings.themeData.theme,
									"Default\nArcade\nAnalog\nDuotone\nMachine\nTXT\nCY-PUNK\nCipher\n1-Up",
									[this](uint16_t selected){
										SettingsStruct sett = settings.get();
										sett.themeData = createTheme((Theme) selected);
										settings.set(sett);

										updateVisuals();
									});

	brightnessSlider = new SliderElement(pages[Display], "Brightness", [this](uint8_t value){
		backlight.setBrightness(value);
	}, startingSettings.screenBrightness);

	sleepSlider = new DiscreteSliderElement(pages[Display], "Sleep time", [this](uint8_t value){
		if(value >= Settings::SleepSteps) return;
		auto s = settings.get();
		s.sleepTime = value;
		settings.set(s);
	}, std::vector<const char*>(Settings::SleepText, Settings::SleepText + Settings::SleepSteps), startingSettings.sleepTime);

	addBackButton(Display);

	// ---------- Sound & Lights ----------
	audioSwitch = new BoolElement(pages[SoundLights], "Sound", [](bool value){
		if(value){
			auto status = (StatusCenter*) Services.get(Service::Status);
			status->beep();
		}
	}, startingSettings.notificationSounds);

	ledSwitch = new BoolElement(pages[SoundLights], "LED enable", [this](bool value){
		auto s = settings.get();
		s.ledEnable = value;
		settings.set(s);

		auto status = (StatusCenter*) Services.get(Service::Status);
		status->updateLED();

		if(value){
			status->blink();
		}
	}, startingSettings.ledEnable);

	addBackButton(SoundLights);

	// ---------- Motion ----------
	motionSwitch = new BoolElement(pages[Motion], "Tilt to wake", [this](bool value){
		auto s = settings.get();
		s.motionDetection = value;
		settings.set(s);
	}, startingSettings.motionDetection);

	rotationSwitch = new BoolElement(pages[Motion], "Left-hand mode", [this](bool value){
		auto s = settings.get();
		s.screenRotate = value;
		settings.set(s);
		lvgl->rotateScreen(value);
		lv_obj_invalidate(*this);
		InputLVGL::getInstance()->invertDirections(value);
	}, startingSettings.screenRotate);

	addBackButton(Motion);

	// ---------- Battery ----------
	percLabel = addInfoLabel(BatteryPage);
	timeLabel = addInfoLabel(BatteryPage);

	lowPowerSwitch = new BoolElement(pages[BatteryPage], "Low power", [this](bool value){
		setLowPower(value);
	}, LowPower::isActive());

	deepSleepButton = new LabelElement(pages[BatteryPage], "Deep sleep", [](){
		LowPower::deepSleep(); // only returns if the watch can't sleep
	}, false, LV_ALIGN_LEFT_MID);
	navLabels.push_back(deepSleepButton);

	createBatteryGraph();
	addBackButton(BatteryPage);
	lv_obj_set_style_pad_top(pages[BatteryPage], InfoPageTopPadding, 0);

	// ---------- About ----------
	aboutNameLabel = addInfoLabel(About);
	aboutVersionLabel = addInfoLabel(About);
	lv_obj_t* aboutHint = addInfoLabel(About);
	lv_label_set_text(aboutHint, "Rename and update with FirmDrop");
	lv_obj_set_style_text_opa(aboutHint, LV_OPA_70, 0);
	addBackButton(About);
	lv_obj_set_style_pad_top(pages[About], InfoPageTopPadding, 0);
	refreshAbout();

	// Scroll each page to follow the focused element
	for(auto page : pages){
		const uint32_t count = lv_obj_get_child_cnt(page);
		for(uint32_t i = 0; i < count; ++i){
			lv_obj_t* row = lv_obj_get_child(page, i);
			lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
			lv_obj_add_flag(focusTarget(row), LV_OBJ_FLAG_SCROLL_ON_FOCUS); // the roller inside a picker row
		}
	}

	loadingText = new LabelElement(*this, "Loading...", [](){}, false, LV_ALIGN_CENTER);
	lv_obj_set_align(*loadingText, LV_ALIGN_CENTER);
	lv_obj_add_flag(*loadingText, LV_OBJ_FLAG_HIDDEN);

	decorateSliderRows();
	updateBattery();
	showPage(Menu);
}

// ---------- Slider rows ----------

void SettingsScreen::decorateSliderRows(){
	const lv_color_t color = settings.get().themeData.primaryColor;

	for(auto page : pages){
		const uint32_t count = lv_obj_get_child_cnt(page);
		for(uint32_t i = 0; i < count; ++i){
			lv_obj_t* row = lv_obj_get_child(page, i);
			lv_obj_t* slider = findInputWidget(row, 2);
			if(slider == nullptr || !lv_obj_check_type(slider, &lv_slider_class)) continue;

			// Box: invisible normally, solid while the slider is focused (blinking while it's being adjusted)
			lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
			lv_obj_set_style_border_color(row, color, LV_PART_MAIN);
			lv_obj_set_style_border_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
			lv_obj_set_style_border_opa(row, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_FOCUSED);

			auto sync = [](lv_event_t* e){
				syncRowState((lv_obj_t*) lv_event_get_user_data(e), lv_event_get_target(e));
			};
			lv_obj_add_event_cb(slider, sync, LV_EVENT_FOCUSED, row);
			lv_obj_add_event_cb(slider, sync, LV_EVENT_DEFOCUSED, row);
			lv_obj_add_event_cb(slider, sync, LV_EVENT_STYLE_CHANGED, row); // the dial toggling edit mode

			sliderRows.push_back(row);
		}
	}
}

// When a page is switched away from, the focused slider is dropped from the input group without a
// "defocus", so clear its row here or the box would still be showing when you come back.
void SettingsScreen::resetSliderRows(){
	for(auto row : sliderRows){
		lv_anim_del(row, blinkRow);
		lv_obj_clear_state(row, LV_STATE_FOCUSED | LV_STATE_EDITED);
	}
}

// ---------- Battery page ----------

static void setLabelText(lv_obj_t* label, const char* text){
	if(label != nullptr && strcmp(lv_label_get_text(label), text) != 0){
		lv_label_set_text(label, text);
	}
}

void SettingsScreen::updateBattery(){
	BatteryMonitor::update((Battery*) Services.get(Service::Battery));
	setLabelText(percLabel, BatteryMonitor::percText());
	setLabelText(timeLabel, BatteryMonitor::timeText());
	updateBatteryGraph();
}

void SettingsScreen::createBatteryGraph(){
	static_assert(GraphBars == BatteryMonitor::GraphSamples, "graph needs one bar per sample");

	// 120x90 panel; with 1px border + 4px padding the inner area is 110x80
	graphContainer = lv_obj_create(pages[BatteryPage]);
	lv_obj_set_size(graphContainer, 120, 90);
	lv_obj_set_style_bg_opa(graphContainer, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(graphContainer, 1, 0);
	lv_obj_set_style_border_color(graphContainer, settings.get().themeData.primaryColor, 0);
	lv_obj_set_style_pad_all(graphContainer, 4, 0);

	// Focusable, so the encoder can scroll down to it like to any other row
	lv_obj_add_flag(graphContainer, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_clear_flag(graphContainer, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_outline_color(graphContainer, lv_color_white(), LV_STATE_FOCUSED);
	lv_obj_set_style_outline_width(graphContainer, 1, LV_STATE_FOCUSED);
	lv_obj_set_style_outline_pad(graphContainer, 1, LV_STATE_FOCUSED);
	lv_obj_set_style_outline_opa(graphContainer, LV_OPA_COVER, LV_STATE_FOCUSED);

	const lv_coord_t barWidth = 6;
	const lv_coord_t gap = 3;
	const lv_coord_t startX = 3;

	for(uint8_t i = 0; i < GraphBars; i++){
		graphBars[i] = lv_obj_create(graphContainer);
		lv_obj_set_width(graphBars[i], barWidth);
		// The theme makes a plain object transparent, so the bars have to ask for a solid fill
		lv_obj_set_style_bg_opa(graphBars[i], LV_OPA_COVER, 0);
		lv_obj_set_style_border_width(graphBars[i], 0, 0);
		lv_obj_set_style_outline_width(graphBars[i], 0, 0);
		lv_obj_set_style_shadow_width(graphBars[i], 0, 0);
		lv_obj_set_style_radius(graphBars[i], 1, 0);
		lv_obj_clear_flag(graphBars[i], LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_clear_flag(graphBars[i], LV_OBJ_FLAG_CLICKABLE);
		lv_obj_align(graphBars[i], LV_ALIGN_BOTTOM_LEFT, startX + i * (barWidth + gap), 0);
		shownBars[i] = UnknownBar;
	}
}

void SettingsScreen::updateBatteryGraph(){
	if(graphContainer == nullptr) return;

	const lv_coord_t maxHeight = 80;
	const uint8_t* values = BatteryMonitor::history();

	for(uint8_t i = 0; i < GraphBars; i++){
		const uint8_t value = values[i];
		if(value == shownBars[i]) continue; // only redraw bars that changed
		shownBars[i] = value;

		lv_obj_t* bar = graphBars[i];
		if(value == BatteryMonitor::NoSample){
			// No reading for this slot yet: a faint 1px tick, so it looks like a graph waiting for
			// data and not like a missing one. It isn't a value.
			lv_obj_set_height(bar, 1);
			lv_obj_set_style_bg_color(bar, lv_color_hex(0x6C7086), 0);
			lv_obj_set_style_bg_opa(bar, LV_OPA_50, 0);
			continue;
		}
		lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

		if(value == BatteryMonitor::ChargingSample){
			// Level is unknown while charging, so draw a short marker, not a fake 100% bar
			lv_obj_set_height(bar, 6);
			lv_obj_set_style_bg_color(bar, lv_color_hex(0x89B4FA), 0);
			continue;
		}

		const uint8_t level = value > 100 ? 100 : value;
		lv_coord_t h = (level * maxHeight) / 100;
		if(h < 2) h = 2;
		lv_obj_set_height(bar, h);

		const lv_color_t color = (level < 20) ? lv_color_hex(0xF38BA8) :
								 (level < 50) ? lv_color_hex(0xF9E2AF) : lv_color_hex(0xA6E3A1);
		lv_obj_set_style_bg_color(bar, color, 0);
	}
}

void SettingsScreen::setLowPower(bool enabled){
	// Setting the switch to match the current state (when Settings opens) must not change anything
	if(enabled == LowPower::isActive()) return;

	if(enabled){
		// Remember what is set now, even if it's already low, so switching low power off puts it back
		savedBrightness = brightnessSlider->getValue();
		savedMotion = motionSwitch->getValue();
		hasSavedPrefs = true;

		if(savedBrightness > LowPowerBrightness){
			brightnessSlider->setValue(LowPowerBrightness);
		}
		motionSwitch->setValue(false);
	}else{
		brightnessSlider->setValue(hasSavedPrefs ? savedBrightness : FallbackBrightness);
		motionSwitch->setValue(hasSavedPrefs ? savedMotion : true);
		hasSavedPrefs = false;
	}

	backlight.setBrightness(brightnessSlider->getValue());
	LowPower::apply(enabled);
}
