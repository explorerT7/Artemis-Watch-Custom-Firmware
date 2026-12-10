#include "StorageInfo.h"
#include <esp_partition.h>
#include <esp_flash.h>
#include <esp_spiffs.h>
#include <nvs.h>

// LittleFS isn't part of core ESP-IDF, so only use it if the project has it
#if __has_include(<esp_littlefs.h>)
#include <esp_littlefs.h>
#define STORAGEINFO_HAS_LITTLEFS 1
#endif

StorageInfo StorageInfo::read(){
	StorageInfo info;

	// Both SPIFFS and LittleFS partitions use the "SPIFFS" partition subtype
	esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
	uint32_t partitionBytes = 0;
	while(it != nullptr){
		const esp_partition_t* part = esp_partition_get(it);
		info.hasFiles = true;
		partitionBytes += part->size;

		size_t total = 0, used = 0;
		bool ok = esp_spiffs_info(part->label, &total, &used) == ESP_OK;
#ifdef STORAGEINFO_HAS_LITTLEFS
		if(!ok){
			total = used = 0;
			ok = esp_littlefs_info(part->label, &total, &used) == ESP_OK;
		}
#endif
		if(ok){
			info.filesKnown = true;
			info.filesTotal += total;
			info.filesUsed += used;
		}

		it = esp_partition_next(it); // releases the iterator once it reaches the end
	}
	if(!info.filesKnown){
		info.filesTotal = partitionBytes; // best we can say: how big the partition is
	}

	nvs_stats_t stats;
	if(nvs_get_stats(nullptr, &stats) == ESP_OK && stats.total_entries > 0){
		info.nvsKnown = true;
		info.nvsUsedPercent = (uint32_t) ((uint64_t) stats.used_entries * 100 / stats.total_entries);
	}

	uint32_t flash = 0;
	if(esp_flash_get_size(nullptr, &flash) == ESP_OK){
		info.flashSize = flash;
	}

	return info;
}
