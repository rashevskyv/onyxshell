// Перегляд onyxoverlay на ПК: заглушки системних функцій libnx. Справжній код оверлея (main.cpp, gfx.cpp) збирається
// без змін, а ці функції повертають правдоподібні значення (гра запущена, 64 % батареї, 21:47…) — і кадри пишуться у файл.
#pragma once
#define _USE_MATH_DEFINES
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <chrono>
#include <string>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef u32 Result; typedef u32 Handle;
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
#define INVALID_HANDLE 0u
#define MAKERESULT(m, d) (((m) & 0x1FF) | ((d) << 9))
#define MAKEHOSVERSION(a, b, c) (((u32)(a) << 16) | ((u32)(b) << 8) | (u32)(c))
enum { Module_Libnx = 345 };
enum { LibnxError_InitFail_SM = 2 };

// ---------- стан, яким керує перегляд ----------
namespace host {
inline u64 fakeDown = 0;                       // кнопки, «натиснуті» в цьому кадрі
inline float bright = .62f, vol = .45f;
inline bool wifi = true, bt = true, autoB = true, hasGame = true;
inline u32 pct = 64;
inline bool charger = false;
inline const char* gameName = "The Legend of a Very Long Game Name: Definitive Edition";
inline unsigned char* iconJpg = nullptr; inline size_t iconSize = 0;
inline u8 fbs[2][2048 * 720 * 4];              // два буфери по черзі, як на консолі
inline u8* fb = fbs[0];                       // той, що на екрані
inline u64 tick() { using namespace std::chrono; return (u64)duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count() * 192 / 10000; }
inline u64 extraNs = 0;                        // перегляд «перемотує» час між кадрами
}

// ---------- час і потоки ----------
inline u64 armGetSystemTick() { return host::tick() + host::extraNs * 192 / 10000; }
inline u64 armTicksToNs(u64 t) { return t * 10000 / 192; }
inline u64 armNsToTicks(u64 ns) { return ns * 192 / 10000; }
inline void svcSleepThread(s64) {}
inline Result svcCloseHandle(Handle) { return 0; }
inline Result svcWaitSynchronizationSingle(Handle, u64) { return 1; }
inline Result svcAcceptSession(Handle*, Handle) { return 1; }
inline void diagAbortWithResult(Result r) { fprintf(stderr, "abort 0x%X\n", r); std::exit(1); }
typedef struct { int x; } Thread;
typedef u32 Mutex;
inline Result threadCreate(Thread*, void (*)(void*), void*, void*, size_t, int, int) { return 1; }
inline Result threadStart(Thread*) { return 1; }
inline Result threadWaitForExit(Thread*) { return 0; }
inline Result threadClose(Thread*) { return 0; }
inline void mutexInit(Mutex*) {} inline void mutexLock(Mutex*) {} inline void mutexUnlock(Mutex*) {}
typedef struct { Handle revent; } Event;
inline void eventClose(Event*) {}
inline Result eventWait(Event*, u64) { return 1; }
inline bool eventActive(Event*) { return false; }
inline Result svcWaitSynchronization(s32*, const Handle*, s32, u64) { return 1; }
#define R_VALUE(r) (r)
#define KERNELRESULT(x) 0xEA01
inline Event* appletGetMessageEvent() { return nullptr; }
inline void eventClear(Event*) {}
inline void eventLoadRemote(Event*, Handle, bool) {}
#define memalign(a, s) _aligned_malloc((s), (a))

// ---------- служби ----------
typedef struct { int x; } Service;
typedef struct { char name[8]; } SmServiceName;
inline SmServiceName smEncodeName(const char* n) { SmServiceName s{}; strncpy(s.name, n, 8); return s; }
inline Result smInitialize() { return 0; } inline void smExit() {}
inline Result smGetService(Service*, const char*) { return 1; }
inline Result smRegisterService(Handle*, SmServiceName, bool, s32) { return 1; }
inline Result smGetServiceOriginal(Handle*, SmServiceName) { return 1; }
inline void serviceClose(Service*) {}
enum { SfOutHandleAttr_HipcCopy = 1, SfBufferAttr_In = 1, SfBufferAttr_Out = 2, SfBufferAttr_HipcMapAlias = 4 };
#define serviceDispatch(s, id, ...) (::Result)1
#define serviceDispatchIn(s, id, in, ...) (::Result)1
#define serviceDispatchOut(s, id, out, ...) (::Result)1
#define serviceDispatchInOut(s, id, in, out, ...) ((void)(in), (void)(out), (::Result)1)
#define tipcDispatchInOut(s, id, in, out, ...) ((void)(in), (out) = 1, (::Result)0)   /* у перегляді всі служби «є» */
inline void* smGetServiceSessionTipc() { return nullptr; }
inline void hosversionSet(u32) {}
inline bool hosversionAtLeast(u32, u32, u32) { return true; }
typedef struct { u8 major, minor, micro; char display_version[0x18]; } SetSysFirmwareVersion;
inline Result setsysInitialize() { return 0; } inline void setsysExit() {}
inline Result setsysGetFirmwareVersion(SetSysFirmwareVersion* v) { *v = { 23, 6, 0 }; return 0; }
inline Result setsysGetBluetoothEnableFlag(bool* b) { *b = host::bt; return 0; }
inline Result setsysSetBluetoothEnableFlag(bool b) { host::bt = b; return 0; }
enum SetSysAudioDevice { SetSysAudioDevice_Console = 0, SetSysAudioDevice_Headphone = 1, SetSysAudioDevice_Tv = 2 };
struct SetSysAudioVolume { u32 unk_x0; u8 volume; };
inline Result setsysGetAudioVolume(SetSysAudioDevice, SetSysAudioVolume* v) { *v = {}; return 0; }
inline Result setsysSetAudioVolume(SetSysAudioDevice, const SetSysAudioVolume*) { return 0; }
inline Result bpcInitialize() { return 1; } inline Result bpcRebootSystem() { return 1; }

// ---------- файли ----------
typedef struct { int x; } FsFileSystem;
inline Result fsInitialize() { return 0; } inline void fsExit() {}
inline Result fsdevMountSdmc() { return 0; } inline void fsdevUnmountAll() {}
inline FsFileSystem* fsdevGetDeviceFileSystem(const char*) { static FsFileSystem f; return &f; }
inline Result fsFsGetFreeSpace(FsFileSystem*, const char*, s64* v) { *v = 212000000000LL; return 0; }
inline Result fsFsGetTotalSpace(FsFileSystem*, const char*, s64* v) { *v = 476000000000LL; return 0; }

// ---------- applet ----------
enum AppletType { AppletType_OverlayApplet = 2 };
enum AppletOperationMode { AppletOperationMode_Handheld = 0, AppletOperationMode_Console = 1 };
inline Result appletInitialize() { return 0; } inline void appletExit() {}
inline u64 appletGetAppletResourceUserId() { return 0; }
inline Result appletGetMessage(u32*) { return 1; }
inline AppletOperationMode appletGetOperationMode() { return AppletOperationMode_Handheld; }
inline Result appletBeginToWatchShortHomeButtonMessage() { return 0; }
inline Result appletEndToWatchShortHomeButtonMessage() { return 0; }
inline Result appletGetApplicationIdForLogo(u64* id) { *id = 0; return 0; }
inline Result appletIsHealthWarningRequired(bool* b) { *b = false; return 0; }
inline Result appletSetHealthWarningShowingState(bool) { return 0; }
inline Service* appletGetServiceSession_Functions() { static Service s; return &s; }

// ---------- ввід і вібрація ----------
enum { HidNpadButton_A = 1 << 0, HidNpadButton_B = 1 << 1, HidNpadButton_Y = 1 << 3, HidNpadButton_L = 1 << 6, HidNpadButton_R = 1 << 7,
       HidNpadButton_ZL = 1 << 8, HidNpadButton_ZR = 1 << 9,
       HidNpadButton_AnyLeft = 1 << 12, HidNpadButton_AnyUp = 1 << 13, HidNpadButton_AnyRight = 1 << 14, HidNpadButton_AnyDown = 1 << 15 };
enum : u64 { HidNpadButton_StickLLeft = 1ULL << 16, HidNpadButton_StickLUp = 1ULL << 17, HidNpadButton_StickLRight = 1ULL << 18, HidNpadButton_StickLDown = 1ULL << 19, HidNpadButton_StickRLeft = 1ULL << 20, HidNpadButton_StickRUp = 1ULL << 21, HidNpadButton_StickRRight = 1ULL << 22, HidNpadButton_StickRDown = 1ULL << 23 };
enum HidNpadIdType { HidNpadIdType_No1 = 0, HidNpadIdType_Handheld = 0x20 };
enum HidNpadStyleTag { HidNpadStyleTag_NpadFullKey = 1, HidNpadStyleTag_NpadHandheld = 2, HidNpadStyleTag_NpadJoyDual = 4, HidNpadStyleTag_NpadSystemExt = 1 << 29 };
enum { HidNpadStyleSet_NpadStandard = 0x1F };
typedef struct { u64 x; } PadState;
inline void padConfigureInput(u32, u32) {} inline void padInitializeAny(PadState*) {} inline void padUpdate(PadState*) {}
inline u64 padGetButtonsDown(PadState*) { u64 d = host::fakeDown; host::fakeDown = 0; return d; }
inline u64 padGetButtons(PadState*) { return 0; }
typedef struct { u64 delta_time; u32 attributes, finger_id, x, y, diameter_x, diameter_y, rotation_angle, reserved; } HidTouchState;
typedef struct { u64 sampling_number; s32 count; u32 reserved; HidTouchState touches[16]; } HidTouchScreenState;
inline Result hidInitialize() { return 0; } inline void hidExit() {}
inline void hidInitializeTouchScreen() {}
inline size_t hidGetTouchScreenStates(HidTouchScreenState*, size_t) { return 0; }
inline u32 hidGetNpadStyleSet(HidNpadIdType) { return 0; }
typedef struct { u32 x; } HidVibrationDeviceHandle;
typedef struct { float amp_low, freq_low, amp_high, freq_high; } HidVibrationValue;
inline Result hidInitializeVibrationDevices(HidVibrationDeviceHandle*, s32, HidNpadIdType, HidNpadStyleTag) { return 0; }
inline Result hidSendVibrationValues(const HidVibrationDeviceHandle*, const HidVibrationValue*, s32) { return 0; }
inline Result hidsysInitialize() { return 0; } inline void hidsysExit() {}
inline Service* hidsysGetServiceSession() { static Service s; return &s; }
inline Result hidsysEnableAppletToGetInput(bool) { return 0; }
inline Result hidsysAcquireHomeButtonEventHandle(Event*, bool) { return 1; }
inline Result hidsysAcquireSleepButtonEventHandle(Event*, bool) { return 1; }

// ---------- система: процеси, гра, звук, яскравість, мережа, температура, час, батарея ----------
inline Result pmdmntInitialize() { return 0; } inline void pmdmntExit() {}
inline Result pmdmntGetApplicationProcessId(u64* p) { *p = 0x80; return host::hasGame ? 0 : 1; }
inline Result pmdmntGetProcessId(u64* p, u64) { *p = 0; return 1; }
inline Result pminfoInitialize() { return 0; } inline void pminfoExit() {}
inline Result pminfoGetProgramId(u64* t, u64) { *t = 0x0100000000010000ULL; return 0; }
typedef struct { char name[0x200]; char author[0x100]; } NacpLanguageEntry;
typedef struct { NacpLanguageEntry lang[16]; u8 rest[0x4000 - 16 * 0x300]; } NacpStruct;
typedef struct { NacpStruct nacp; u8 icon[0x20000]; } NsApplicationControlData;
enum NsApplicationControlSource { NsApplicationControlSource_Storage = 1 };
inline Result nsInitialize() { return 0; } inline void nsExit() {}
inline Result nsGetApplicationManagerInterface(Service*) { return 1; }
inline Result nsGetApplicationControlData(NsApplicationControlSource, u64, NsApplicationControlData* d, size_t, u64* sz) {
    memset(&d->nacp, 0, sizeof d->nacp);
    strcpy(d->nacp.lang[0].name, host::gameName);
    size_t n = host::iconSize < sizeof d->icon ? host::iconSize : 0;
    if (n) memcpy(d->icon, host::iconJpg, n);
    *sz = sizeof d->nacp + n;
    return 0;
}
inline Result nacpGetLanguageEntry(NacpStruct* n, NacpLanguageEntry** e) { *e = &n->lang[0]; return 0; }
enum AudioTarget { AudioTarget_Invalid = 0, AudioTarget_Speaker = 1, AudioTarget_Headphone = 2, AudioTarget_Tv = 3 };
inline Result audctlInitialize() { return 0; } inline void audctlExit() {}
inline Result audctlGetSystemOutputMasterVolume(float* v) { *v = host::vol; return 0; }
inline Result audctlSetSystemOutputMasterVolume(float v) { host::vol = v; return 0; }
inline Result audctlGetActiveOutputTarget(AudioTarget* t) { *t = AudioTarget_Speaker; return 0; }
inline Result audctlGetTargetVolume(s32* v, AudioTarget) { *v = s32(host::vol * 15 + .5f); return 0; }
inline Result audctlGetTargetVolumeMax(s32* v) { *v = 15; return 0; }
inline Result audctlGetTargetVolumeMin(s32* v) { *v = 0; return 0; }
inline Result audctlSetTargetVolume(AudioTarget, s32 v) { host::vol = v / 15.f; return 0; }
inline Result audctlIsTargetMute(bool* m, AudioTarget) { *m = false; return 0; }

// ---------- системні шрифти: замість них — схожі шрифти Windows ----------
enum PlServiceType { PlServiceType_User }; enum PlSharedFontType { PlSharedFontType_Standard };
struct PlFontData { u32 type, offset, size; void* address; };
inline Result plInitialize(PlServiceType) { return 0; }
inline Result plGetSharedFontByType(PlFontData* d, PlSharedFontType t) {
    static const char* const FILES[] = { "msgothic.ttc", "msyh.ttc", "msyh.ttc", "msyh.ttc", "malgun.ttf" };
    FILE* f = fopen((std::string("C:/Windows/Fonts/") + FILES[t]).c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END); d->size = u32(ftell(f)); fseek(f, 0, SEEK_SET);
    d->address = malloc(d->size); fread(d->address, 1, d->size, f); fclose(f);
    return 0;
}
typedef struct { void* next; void* buffer; u64 buffer_size, data_size, data_offset; } AudioOutBuffer;
inline Result audoutInitialize() { return 1; } inline void audoutExit() {}
inline Result audoutStartAudioOut() { return 1; } inline Result audoutStopAudioOut() { return 1; }
inline Result audoutAppendAudioOutBuffer(AudioOutBuffer*) { return 1; }
inline Result audoutWaitPlayFinish(AudioOutBuffer**, u32*, u64) { return 1; }
inline Result lblInitialize() { return 0; } inline void lblExit() {}
inline Result lblGetCurrentBrightnessSetting(float* v) { *v = host::bright; return 0; }
inline Result lblSetCurrentBrightnessSetting(float v) { host::bright = v; return 0; }
inline Result lblIsAutoBrightnessControlEnabled(bool* b) { *b = host::autoB; return 0; }
inline Result lblEnableAutoBrightnessControl() { host::autoB = true; return 0; }
inline Result lblDisableAutoBrightnessControl() { host::autoB = false; return 0; }
enum NifmServiceType { NifmServiceType_System = 2 };
enum NifmInternetConnectionType { NifmInternetConnectionType_WiFi = 1, NifmInternetConnectionType_Ethernet = 2 };
enum NifmInternetConnectionStatus { NifmInternetConnectionStatus_Connected = 4 };
inline Result nifmInitialize(NifmServiceType) { return 0; } inline void nifmExit() {}
inline Result nifmIsWirelessCommunicationEnabled(bool* b) { *b = host::wifi; return 0; }
inline Result nifmSetWirelessCommunicationEnabled(bool b) { host::wifi = b; return 0; }
inline Result nifmGetInternetConnectionStatus(NifmInternetConnectionType* t, u32* s, NifmInternetConnectionStatus* st) {
    *t = NifmInternetConnectionType_WiFi; *s = 3; *st = NifmInternetConnectionStatus_Connected; return host::wifi ? 0 : 1;
}
typedef struct { int x; } TsSession;
enum { TsDeviceCode_LocationExternal = 0x41000001, TsLocation_External = 1 };
inline Result tsInitialize() { return 0; } inline void tsExit() {}
inline Result tsOpenSession(TsSession*, u32) { return 0; }
inline Result tsSessionGetTemperature(TsSession*, float* t) { *t = 41.f; return 0; }
inline void tsSessionClose(TsSession*) {}
inline Result tsGetTemperature(u32, s32* t) { *t = 41; return 0; }
enum TimeType { TimeType_UserSystemClock = 0, TimeType_LocalSystemClock = 1 };
typedef struct { u16 year; u8 month, day, hour, minute, second, pad; } TimeCalendarTime;
typedef struct { u32 wday, yday; char tz[8]; u32 dst; s32 offset; } TimeCalendarAdditionalInfo;
inline Result timeInitialize() { return 0; } inline void timeExit() {}
inline Result timeGetCurrentTime(TimeType, u64* t) { *t = 1; return 0; }
inline Result timeToCalendarTimeWithMyRule(u64, TimeCalendarTime* c, TimeCalendarAdditionalInfo*) { *c = { 2026, 12, 13, 21, 47, 0, 0 }; return 0; }
enum PsmChargerType { PsmChargerType_Unconnected = 0, PsmChargerType_EnoughPower = 1 };
inline Result psmInitialize() { return 0; } inline void psmExit() {}
inline Result psmGetBatteryChargePercentage(u32* p) { *p = host::pct; return 0; }
inline Result psmGetChargerType(PsmChargerType* c) { *c = host::charger ? PsmChargerType(1) : PsmChargerType_Unconnected; return 0; }

// ---------- зображення ----------
typedef struct { u64 id; } ViDisplay;
typedef struct { u64 layer_id; } ViLayer;
typedef struct { int x; } NWindow;
struct Framebuffer { u32 w, h, fmt; u32 fb_size = 1280 * 768 * 4; };
enum ViServiceType { ViServiceType_Default = -1, ViServiceType_Manager = 1 };
enum ViLayerFlags { ViLayerFlags_None = 0 };
enum ViScalingMode { ViScalingMode_FitToLayer = 2 };
enum ViLayerStack { ViLayerStack_Default = 0, ViLayerStack_Lcd, ViLayerStack_Screenshot, ViLayerStack_Recording, ViLayerStack_LastFrame,
                    ViLayerStack_Arbitrary, ViLayerStack_ApplicationForDebug, ViLayerStack_Null };
enum { PIXEL_FORMAT_RGBA_8888 = 1, PIXEL_FORMAT_RGBA_4444 = 7 };
inline Result viInitialize(ViServiceType) { return 0; } inline void viExit() {}
inline Result viOpenDefaultDisplay(ViDisplay*) { return 0; }
inline Result viGetDisplayVsyncEvent(ViDisplay*, Event*) { return 1; }
inline Result viCreateManagedLayer(const ViDisplay*, ViLayerFlags, u64, u64*) { return getenv("ONYX_FALLBACK") ? 0x123 : 0; }   // ONYX_FALLBACK=1 — перевірити запасний шлях
inline Result viCreateLayer(const ViDisplay*, ViLayer*) { return 0; }
inline Result viSetLayerScalingMode(ViLayer*, ViScalingMode) { return 0; }
inline Result viGetZOrderCountMax(const ViDisplay*, s32* z) { *z = 0; return 0; }
inline Result viSetLayerZ(ViLayer*, s32) { return 0; }
inline Result viSetLayerSize(ViLayer*, s32, s32) { return 0; }
inline Result viSetLayerPosition(ViLayer*, float, float) { return 0; }
inline Result viDestroyManagedLayer(ViLayer*) { return 0; }
inline Result viCloseLayer(ViLayer*) { return 0; }
inline Result viCloseDisplay(ViDisplay*) { return 0; }
inline Service* viGetSession_IManagerDisplayService() { static Service s; return &s; }
inline Result nwindowCreateFromLayer(NWindow*, const ViLayer*) { return 0; }
inline void nwindowClose(NWindow*) {}
inline Result framebufferCreate(Framebuffer* fb, NWindow*, u32 w, u32 h, u32 fmt, u32) { if (fb) { fb->w = w; fb->h = h; fb->fmt = fmt; } return 0; }
inline Result framebufferMakeLinear(Framebuffer*) { return 0; }
inline void framebufferClose(Framebuffer*) {}
inline void* framebufferBegin(Framebuffer*, u32* stride);   // у preview.cpp: stride = ширина шару × 4
inline void framebufferEnd(Framebuffer*) {}

// ---------- Bluetooth-аудіо (btm:sys): кілька вигаданих пристроїв ----------
typedef struct { u8 address[6]; } BtdrvAddress;
typedef struct { BtdrvAddress addr; char name[0x20]; u8 pad[0x40]; } BtmAudioDevice;
namespace host {
inline BtmAudioDevice btDevs[3] = { { { { 1,2,3,4,0xA1,0xB2 } }, "AirPods Pro" }, { { { 1,2,3,4,0xC3,0xD4 } }, "WH-1000XM4" }, { { { 1,2,3,4,0xE5,0xF6 } }, "" } };
inline bool btScan = false;
}
inline Result btmsysInitialize() { return 0; } inline void btmsysExit() {}
inline Result btmsysIsConnectingAudioDevice(bool* b) { *b = false; return 0; }
inline Result btmsysStartAudioDeviceDiscovery() { host::btScan = true; return 0; }
inline Result btmsysStopAudioDeviceDiscovery() { host::btScan = false; return 0; }
inline Result btmsysGetConnectedAudioDevices(BtmAudioDevice* o, s32, s32* n) { o[0] = host::btDevs[0]; *n = 1; return 0; }
inline Result btmsysGetPairedAudioDevices(BtmAudioDevice* o, s32, s32* n) { o[0] = host::btDevs[0]; o[1] = host::btDevs[1]; *n = 2; return 0; }
inline Result btmsysGetDiscoveredAudioDevice(BtmAudioDevice* o, s32, s32* n) { o[0] = host::btDevs[2]; *n = 1; return 0; }
inline Result btmsysConnectAudioDevice(BtdrvAddress) { return 0; }
inline Result btmsysDisconnectAudioDevice(BtdrvAddress) { return 0; }
inline Result btmsysRemoveAudioDevicePairing(BtdrvAddress) { return 0; }
