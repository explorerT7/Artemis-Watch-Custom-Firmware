#ifndef ARTEMIS_FIRMWARE_STORAGEINFO_H
#define ARTEMIS_FIRMWARE_STORAGEINFO_H

#include <cstdint>

// How much of the watch's flash storage is used and free.
struct StorageInfo {
	// File storage (the SPIFFS/LittleFS partition(s)): themes, images, etc.
	bool hasFiles = false;     // such a partition exists
	bool filesKnown = false;   // used/free could be read (the file system is mounted)
	uint32_t filesTotal = 0;   // bytes; usable capacity if known, else the raw partition size
	uint32_t filesUsed = 0;    // bytes, only valid if filesKnown

	// Settings storage (NVS)
	bool nvsKnown = false;
	uint32_t nvsUsedPercent = 0;

	// The whole flash chip
	uint32_t flashSize = 0;    // bytes

	static StorageInfo read();
};

#endif //ARTEMIS_FIRMWARE_STORAGEINFO_H
