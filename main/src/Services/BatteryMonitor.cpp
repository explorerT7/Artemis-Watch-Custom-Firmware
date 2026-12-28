#include "BatteryMonitor.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <esp_timer.h>

namespace BatteryMonitor {
namespace {

constexpr uint64_t SampleIntervalMs = 5ULL * 60ULL * 1000ULL; // one bar per 5 min -> 12 bars = last hour
constexpr uint64_t TrackingGapMs = 10ULL * 1000ULL;           // bigger gap = we weren't watching
constexpr uint64_t MinRateWindowMs = 60ULL * 1000ULL;

// The Battery class stops sampling while plugged in, and takes a fresh reading
// (resetEma) once it sees the unplug, after its 500 ms hysteresis. A few seconds covers that.
constexpr uint64_t UnplugSettleMs = 3ULL * 1000ULL;
// Right after charging, the battery's voltage is still raised and sinks back over several
// minutes. The percentage is voltage-based, so it falls faster than the real drain during
// that time. Don't measure the rate then.
constexpr uint64_t RateHoldoffAfterUnplugMs = 10ULL * 60ULL * 1000ULL;
constexpr int MaxNormalStep = 2;           // a bigger drop is a jump, not a real 1% step
constexpr float MaxPlausibleRate = 100.0f; // %/h, anything above is a bad reading
constexpr float RateSmoothing = 0.3f;

uint64_t nowMs(){
	return (uint64_t) (esp_timer_get_time() / 1000);
}

// Discharge rate, measured between two percentage changes so the timing isn't skewed by
// where inside a 1% step the measurement started. Only tracked while unplugged: the BMS
// reports 100% whenever charging.
struct RateTracker {
	bool started = false;
	int16_t lastPerc = -1;
	uint64_t lastSeenMs = 0;
	bool anchored = false;
	int16_t anchorPerc = -1;
	uint64_t anchorMs = 0;
	bool valid = false;
	float pctPerHour = 0.0f;
};

uint8_t hist[GraphSamples];
uint64_t lastSampleMs = 0;
bool historyStarted = false;

RateTracker rate;

bool wasPluggedIn = false;
uint64_t unpluggedAtMs = 0;
bool hasLastRealPerc = false;
uint8_t lastRealPerc = 0;
bool hasPendingRealPerc = false;
uint8_t pendingRealPerc = 0;

char percBuf[48] = "Battery: --%";
char timeBuf[48] = "Reading battery...";

// Rightmost bar is always the live reading. Each time a sample interval passes, the bars shift
// left. Intervals with no reading stay empty instead of being filled with made-up values.
void recordHistory(uint8_t value, uint64_t now){
	if(!historyStarted){
		memset(hist, NoSample, sizeof(hist));
		hist[GraphSamples - 1] = value;
		lastSampleMs = now;
		historyStarted = true;
		return;
	}

	const uint64_t steps = (now - lastSampleMs) / SampleIntervalMs;
	if(steps > 0){
		const uint8_t shift = (steps >= GraphSamples) ? GraphSamples : (uint8_t) steps;
		memmove(hist, hist + shift, GraphSamples - shift);
		memset(hist + (GraphSamples - shift), NoSample, shift);
		lastSampleMs += steps * SampleIntervalMs;
	}
	hist[GraphSamples - 1] = value;
}

void updateRate(uint8_t perc, uint64_t now){
	RateTracker& r = rate;

	// First reading, or we weren't watching for a while. We don't know when the last change
	// happened, so keep the known rate but start a fresh measurement window.
	const bool gap = !r.started || r.lastPerc < 0 || (now - r.lastSeenMs > TrackingGapMs);
	r.started = true;
	r.lastSeenMs = now;
	if(gap){
		r.anchored = false;
		r.lastPerc = perc;
		return;
	}

	if(perc == r.lastPerc) return;

	const int delta = (int) perc - r.lastPerc;
	r.lastPerc = perc;

	// A rise, or a drop bigger than a normal step, is noise or a jump. It isn't a clean step
	// edge, so drop the window and wait for the next real step.
	if(delta > 0 || -delta > MaxNormalStep){
		r.anchored = false;
		return;
	}

	// Start the window exactly on a real step
	if(!r.anchored){
		r.anchorPerc = perc;
		r.anchorMs = now;
		r.anchored = true;
		return;
	}

	const uint64_t elapsed = now - r.anchorMs;
	if(elapsed < MinRateWindowMs) return; // too short to be meaningful, keep accumulating

	const float hours = (float) elapsed / 3600000.0f;
	const float measured = (float) (r.anchorPerc - (int) perc) / hours;
	r.anchorPerc = perc;
	r.anchorMs = now;

	if(measured <= 0.0f || measured > MaxPlausibleRate) return;

	r.pctPerHour = r.valid ? r.pctPerHour + RateSmoothing * (measured - r.pctPerHour) : measured;
	r.valid = true;
}

} // namespace

void update(Battery* battery){
	if(battery == nullptr) return;

	const auto state = battery->getChargingState();
	const uint64_t now = nowMs();

	// The BMS reports 100% the whole time the battery is plugged in, so a reading taken while
	// plugged in says nothing about the real level.
	const bool pluggedIn = (state == Battery::ChargingState::Charging ||
							state == Battery::ChargingState::Full);

	if(pluggedIn){
		wasPluggedIn = true;
		hasPendingRealPerc = false; // may already include the charger's voltage
		rate.lastPerc = -1;         // forces a fresh window after unplugging; the known rate is kept
		rate.anchored = false;
		recordHistory(ChargingSample, now);

		if(state == Battery::ChargingState::Full){
			snprintf(percBuf, sizeof(percBuf), "Battery: full");
			snprintf(timeBuf, sizeof(timeBuf), "Fully charged");
		}else{
			snprintf(percBuf, sizeof(percBuf), "Battery: charging");
			if(hasLastRealPerc){
				snprintf(timeBuf, sizeof(timeBuf), "Was %u%% when plugged in", (unsigned) lastRealPerc);
			}else{
				snprintf(timeBuf, sizeof(timeBuf), "Level unknown while charging");
			}
		}
		return;
	}

	if(wasPluggedIn){
		wasPluggedIn = false;
		unpluggedAtMs = now;
	}

	// Right after unplugging, the reading is still falling from the fake 100%
	const bool settling = (unpluggedAtMs != 0) && (now - unpluggedAtMs < UnplugSettleMs);
	if(settling){
		recordHistory(NoSample, now);
		snprintf(percBuf, sizeof(percBuf), "Battery: --%%");
		snprintf(timeBuf, sizeof(timeBuf), "Reading battery...");
		return;
	}

	uint8_t perc = battery->getPerc();
	if(perc > 100) perc = 100;

	// The charger is detected ~500 ms after plugging in, and Battery keeps sampling (reading the
	// charger's voltage) until then. So for "was X% when plugged in", use the reading from one
	// update earlier, which is from before the plug.
	if(hasPendingRealPerc){
		lastRealPerc = pendingRealPerc;
		hasLastRealPerc = true;
	}
	pendingRealPerc = perc;
	hasPendingRealPerc = true;

	recordHistory(perc, now);
	const bool rateHoldoff = (unpluggedAtMs != 0) && (now - unpluggedAtMs < RateHoldoffAfterUnplugMs);
	if(rateHoldoff){
		rate.lastPerc = -1; // keep the known rate, just don't measure yet
		rate.anchored = false;
	}else{
		updateRate(perc, now);
	}

	const uint16_t mv = battery->getVoltage();
	char vbuf[24] = "";
	if(mv != 0){
		// At 0% / 100% the reading is capped, so the real voltage may be beyond it
		const char* bound = (perc >= 100) ? ">=" : (perc == 0) ? "<=" : "";
		const unsigned cv = ((unsigned) mv + 5) / 10; // hundredths of a volt, rounded
		snprintf(vbuf, sizeof(vbuf), " (%s%u.%02uV)", bound, cv / 100, cv % 100);
	}
	snprintf(percBuf, sizeof(percBuf), "Battery: %u%%%s", (unsigned) perc, vbuf);

	// The time estimate comes only from the measured drain rate. Until there is one, say so.
	if(!rate.valid){
		snprintf(timeBuf, sizeof(timeBuf), "Measuring drain...");
		return;
	}

	const uint32_t mins = (uint32_t) lroundf((float) perc / rate.pctPerHour * 60.0f);
	if(mins > 99 * 60 + 59){
		snprintf(timeBuf, sizeof(timeBuf), "Left >99h (-%.1f%%/h)", rate.pctPerHour);
	}else{
		snprintf(timeBuf, sizeof(timeBuf), "Left ~%luh %02lum (-%.1f%%/h)",
				 (unsigned long) (mins / 60), (unsigned long) (mins % 60), rate.pctPerHour);
	}
}

const char* percText(){
	return percBuf;
}

const char* timeText(){
	return timeBuf;
}

const uint8_t* history(){
	if(!historyStarted){
		memset(hist, NoSample, sizeof(hist)); // nothing recorded yet: draw no bars
	}
	return hist;
}

} // namespace BatteryMonitor
