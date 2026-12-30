#include "WatchStatus.h"
#include "WatchInfo.h"
#include "StorageInfo.h"
#include "Devices/Battery.h"
#include "Util/Services.h"
#include <cstdio>

// The name is printable ASCII (WatchInfo enforces it), so only quotes and backslashes need escaping
static void appendEscaped(std::string& out, const std::string& text){
	for(char c : text){
		if(c == '"' || c == '\\'){
			out += '\\';
		}
		out += c;
	}
}

static void appendNumberOrNull(std::string& out, bool known, unsigned long value){
	if(!known){
		out += "null";
		return;
	}
	char buf[16];
	snprintf(buf, sizeof(buf), "%lu", value);
	out += buf;
}

std::string WatchStatus::json(){
	std::string out;
	out.reserve(320);

	out += "{\"v\":";
	out += std::to_string(Version);
	out += ",\"name\":\"";
	appendEscaped(out, WatchInfo::getName());
	out += "\",\"fw\":\"";
	out += WatchInfo::FirmwareVersion;
	out += "\"";

	// ---- Battery ----
	out += ",\"battery\":";
	auto battery = (Battery*) Services.get(Service::Battery);
	if(battery == nullptr){
		out += "null";
	}else{
		const auto state = battery->getChargingState();
		const char* stateText = (state == Battery::ChargingState::Unplugged) ? "unplugged" :
								(state == Battery::ChargingState::Charging) ? "charging" : "full";

		// While plugged in the reading is meaningless, so only report it when unplugged
		const bool readable = (state == Battery::ChargingState::Unplugged);
		unsigned perc = battery->getPerc();
		if(perc > 100) perc = 100;
		const unsigned mv = battery->getVoltage();

		out += "{\"state\":\"";
		out += stateText;
		out += "\",\"percent\":";
		appendNumberOrNull(out, readable, perc);
		out += ",\"voltage_mv\":";
		appendNumberOrNull(out, readable && mv != 0, mv);
		out += "}";
	}

	// ---- Storage ----
	const StorageInfo info = StorageInfo::read();
	out += ",\"storage\":{\"files_total\":";
	appendNumberOrNull(out, info.hasFiles, info.filesTotal);
	out += ",\"files_used\":";
	appendNumberOrNull(out, info.hasFiles && info.filesKnown, info.filesUsed);
	out += ",\"settings_used_percent\":";
	appendNumberOrNull(out, info.nvsKnown, info.nvsUsedPercent);
	out += ",\"flash_total\":";
	appendNumberOrNull(out, info.flashSize > 0, info.flashSize);
	out += "}}";

	return out;
}
