#include "WatchInfoSerial.h"
#include "WatchInfo.h"
#include "WatchStatus.h"
#include <sdkconfig.h>
#include <esp_log.h>

static const char* TAG = "WatchInfoSerial";

// ---- Console port access (USB Serial/JTAG or UART) ----
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include <driver/usb_serial_jtag.h>
#define WATCHSERIAL_SUPPORTED 1

static bool portInit(){
	usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
	const esp_err_t err = usb_serial_jtag_driver_install(&cfg);
	return err == ESP_OK || err == ESP_ERR_INVALID_STATE; // already installed is fine
}

static int portRead(uint8_t* buf, size_t len, TickType_t wait){
	return usb_serial_jtag_read_bytes(buf, len, wait);
}

static void portWrite(const uint8_t* data, size_t len){
	usb_serial_jtag_write_bytes(data, len, pdMS_TO_TICKS(200)); // not forever: nobody may be listening
}

#elif CONFIG_ESP_CONSOLE_UART
#include <driver/uart.h>
#define WATCHSERIAL_SUPPORTED 1

static constexpr uart_port_t ConsoleUart = (uart_port_t) CONFIG_ESP_CONSOLE_UART_NUM;

static bool portInit(){
	const esp_err_t err = uart_driver_install(ConsoleUart, 512, 0, 0, nullptr, 0);
	return err == ESP_OK || err == ESP_ERR_INVALID_STATE;
}

static int portRead(uint8_t* buf, size_t len, TickType_t wait){
	return uart_read_bytes(ConsoleUart, buf, len, wait);
}

static void portWrite(const uint8_t* data, size_t len){
	uart_write_bytes(ConsoleUart, data, len);
}
#endif

WatchInfoSerial::WatchInfoSerial() : Threaded("WatchSerial", 4 * 1024){
#ifdef WATCHSERIAL_SUPPORTED
	if(!portInit()){
		ESP_LOGW(TAG, "Couldn't set up the console port, USB rename is off");
		return;
	}
	start();
	// printf, not ESP_LOG: shows up even if log levels hide everything else
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
	printf("WatchInfoSerial: listening on USB Serial/JTAG\n");
#else
	printf("WatchInfoSerial: listening on UART %d\n", (int) CONFIG_ESP_CONSOLE_UART_NUM);
#endif
#else
	printf("WatchInfoSerial: console isn't USB Serial/JTAG or UART, USB rename is off\n");
	ESP_LOGW(TAG, "Console isn't USB Serial/JTAG or UART, USB rename is off");
#endif
}

WatchInfoSerial::~WatchInfoSerial(){
	stop(0);
}

#ifdef WATCHSERIAL_SUPPORTED

void WatchInfoSerial::loop(){
	uint8_t buf[32];
	const int n = portRead(buf, sizeof(buf), pdMS_TO_TICKS(200));

	for(int i = 0; i < n; i++){
		const char c = (char) buf[i];

		if(c == '\n' || c == '\r'){
			if(!discarding && !line.empty()){
				handleLine(line);
			}
			line.clear();
			discarding = false;
		}else if(!discarding){
			if(line.size() < MaxLineLength){
				line += c;
			}else{
				line.clear();
				discarding = true;
			}
		}
	}
}

void WatchInfoSerial::handleLine(const std::string& text){
	// The log shares this port, so find our marker anywhere in the line
	static const std::string Marker = "@WATCH ";
	const size_t at = text.find(Marker);
	if(at == std::string::npos) return;
	const std::string cmd = text.substr(at + Marker.size());
	printf("WatchInfoSerial: got command \"%s\"\n", cmd.c_str());

	if(cmd == "GET"){
		sendInfo();
	}else if(cmd == "STATUS"){
		sendLine("@WATCH STATUS " + WatchStatus::json());
	}else if(cmd.rfind("SET ", 0) == 0){
		if(WatchInfo::setName(cmd.substr(4))){
			ESP_LOGI(TAG, "Name changed to \"%s\"", WatchInfo::getName().c_str());
		}else{
			ESP_LOGW(TAG, "Refused name");
			sendLine("@WATCH ERR");
		}
		sendInfo(); // the browser compares this with what it asked for
	}else{
		ESP_LOGW(TAG, "Unknown command");
		sendLine("@WATCH ERR");
	}
}

void WatchInfoSerial::sendInfo(){
	sendLine(std::string("@WATCH INFO ") + WatchInfo::FirmwareVersion + " " + WatchInfo::getName());
}

void WatchInfoSerial::sendLine(const std::string& text){
	// One write per line, with a leading newline so it starts on a line of its own even if
	// a log message was cut off mid-line
	const std::string out = "\n" + text + "\n";
	portWrite((const uint8_t*) out.data(), out.size());
}

#else

void WatchInfoSerial::loop(){}
void WatchInfoSerial::handleLine(const std::string&){}
void WatchInfoSerial::sendInfo(){}
void WatchInfoSerial::sendLine(const std::string&){}

#endif
