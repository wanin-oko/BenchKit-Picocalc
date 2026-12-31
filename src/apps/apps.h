#pragma once
#include "../capture.h"
#include "../io.h"
#include "../ui.h"

static const uint32_t BAUDS[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 74880, 115200, 230400, 460800, 921600, 1000000, 1500000};
static const int NUM_BAUDS = sizeof(BAUDS) / sizeof(uint32_t);

inline String pinName(int p) { return pins::name(p); }
// Interactive probe assignment: names[i] -> pins[i] (probe indices). false on cancel.
bool assignPins(const char *title, uint16_t accent, const char *const *names, int *pins, int n, bool allowNone = false);
// Pick from a list of strings with a title; returns "" on cancel.
String pickString(const char *title, uint16_t accent, const std::vector<String> &items, const char *emptyMsg);
// Pick an I2C bus and open it. false on cancel/failure.
bool pickI2C(uint16_t accent, uint32_t hz = 100000);
// Pick a UART port and baud. Returns false on cancel.
bool pickUart(const char *title, uint16_t accent, String &dev, uint32_t &baud, bool askBaud = true);
void noHardware(const char *title, uint16_t accent, const std::vector<String> &why);
String timestamp(); // "2026-12-30 23:01:02"

// ---- sniffers ----
void appLogic();
void appUartSniff();
void appI2cSniff();
void appSpiSniff();
void appOneWireSniff();
void appCanSniff();
void appIrSniff();
void appWs2812Sniff();
void appPulse();
// ---- bus tools ----
void appProtoHub();
void appUartTerm();
void appBaud();
void appI2cScan();
void appI2cExplorer();
void appSpiFlash();
void appOneWireScan();
void appNetBridge();
void appGps();
void app595();
void appUsbDevices();
// ---- measure ----
void appVolt();
void appOhm();
void appCap();
void appCont();
void appFreq();
void appPower();
void appLogger();
// ---- scope & gpio ----
void appScope();
void appHeader();
void appPinMatrix();
void appPinMon();
void appGpioExplorer();
// ---- signals & motion ----
void appSigGen();
void appServo();
void appMotor();
void appStepper();
void appIrTx();
// ---- network ----
void appWifiScan();
void appWifiMon();
void appBle();
void appLanScan();
void appPing();
void appWebRemote();
// ---- utilities / system ----
void appCalc();
void appFiles();
void appPinout();
void appShell();
void appScripts();
void appSettings();
void appSysInfo();
void appTop();
// web dashboard runs in the background once enabled
namespace web { bool start(int port); void stop(); bool running(); int port(); }
