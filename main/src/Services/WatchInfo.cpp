#include "WatchInfo.h"
#include <nvs.h>
#include <esp_log.h>
#include <atomic>
#include <mutex>
#include <vector>

static const char* TAG = "WatchInfo";

static constexpr const char* Namespace = "watch";
static constexpr const char* NameKey = "name";

static std::mutex mut;
static std::string cachedName;
static bool loaded = false;
static std::atomic<uint32_t> rev{ 0 };

// Call with `mut` held
static void load(){
	loaded = true;
	cachedName = WatchInfo::DefaultName;

	nvs_handle_t handle;
	if(nvs_open(Namespace, NVS_READONLY, &handle) != ESP_OK) return; // nothing saved yet

	size_t len = 0;
	if(nvs_get_str(handle, NameKey, nullptr, &len) == ESP_OK && len > 1){
		std::vector<char> buf(len);
		if(nvs_get_str(handle, NameKey, buf.data(), &len) == ESP_OK){
			std::string stored(buf.data());
			if(WatchInfo::isValidName(stored)){
				cachedName = stored;
			}
		}
	}
	nvs_close(handle);
}

std::string WatchInfo::getName(){
	std::lock_guard lock(mut);
	if(!loaded) load();
	return cachedName;
}

bool WatchInfo::setName(std::string name){
	// Trim spaces at both ends
	const size_t first = name.find_first_not_of(' ');
	if(first == std::string::npos) return false;
	name = name.substr(first, name.find_last_not_of(' ') - first + 1);

	if(!isValidName(name)) return false;

	std::lock_guard lock(mut);
	if(!loaded) load();

	nvs_handle_t handle;
	esp_err_t err = nvs_open(Namespace, NVS_READWRITE, &handle);
	if(err != ESP_OK){
		ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
		return false;
	}

	err = nvs_set_str(handle, NameKey, name.c_str());
	if(err == ESP_OK) err = nvs_commit(handle);
	nvs_close(handle);

	if(err != ESP_OK){
		ESP_LOGE(TAG, "Saving name failed: %s", esp_err_to_name(err));
		return false;
	}

	if(name != cachedName){
		cachedName = name;
		rev++;
	}
	return true;
}

uint32_t WatchInfo::revision(){
	return rev;
}
