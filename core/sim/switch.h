#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32; typedef int64_t s64; typedef u32 Result; typedef u32 Handle;
#define INVALID_HANDLE 0u
#define R_FAILED(r) ((r)!=0)
#define R_SUCCEEDED(r) ((r)==0)
#define R_VALUE(r) (r)
#define F_OK 0
#define BIT(n) (1u<<(n))
struct Event{int x;}; struct Thread{int x;}; struct Service{int x;}; struct SmServiceName{char name[8];};
inline SmServiceName smEncodeName(const char*n){SmServiceName s{};strncpy(s.name,n,8);return s;}
struct AccountUid{u64 uid[2];}; inline bool accountUidIsValid(const AccountUid*u){return u->uid[0]||u->uid[1];}
enum{ACC_USER_LIST_SIZE=8,AccountServiceType_System=0}; inline Result accountInitialize(int){return 1;} inline void accountExit(){} inline Result accountListAllUsers(AccountUid*,s32,s32*){return 1;}
enum FsSaveDataType{FsSaveDataType_Account}; enum FsSaveDataSpaceId{FsSaveDataSpaceId_User};
enum AppletId{AppletId_LibraryAppletPhotoViewer,AppletId_LibraryAppletMiiEdit,AppletId_LibraryAppletNetConnect}; enum LibAppletMode{LibAppletMode_AllForeground};
enum LibAppletExitReason{LibAppletExitReason_Normal,LibAppletExitReason_Abnormal,LibAppletExitReason_Unexpected}; enum{AppletLaunchParameterKind_PreselectedUser,AlbumLaArg_ShowAllAlbumFilesForHomeMenu};
struct AppletHolder{int id;}; struct AppletApplication{int x;}; struct AppletStorage{int id;}; struct LibAppletArgs{int x;};
inline void libappletArgsCreate(LibAppletArgs*,u32){} inline Result libappletArgsPush(LibAppletArgs*,AppletHolder*){return 0;} inline void libappletArgsSetPlayStartupSound(LibAppletArgs*,bool){} inline Result libappletPushInData(AppletHolder*,const void*,size_t){return 0;}
extern u64 W_us; inline u64 armGetSystemTick(){return W_us;} inline u64 armTicksToNs(u64 t){return t*1000;}
void svcSleepThread(s64 ns); inline void svcCloseHandle(Handle){}
Result svcWaitSynchronizationSingle(Handle,u64); Result svcAcceptSession(Handle*,Handle); Result smRegisterService(Handle*,SmServiceName,bool,s32); Result smGetServiceOriginal(Handle*,SmServiceName); bool simExists(SmServiceName);
inline bool hosversionAtLeast(int,int,int){return false;} inline Service*smGetServiceSession(){return 0;} inline Service*smGetServiceSessionTipc(){return 0;}
#define serviceDispatchInOut(s,id,in,out) ((out)=u8(simExists(in)),Result(0))
#define tipcDispatchInOut(s,id,in,out) ((out)=u8(simExists(in)),Result(0))
struct BtdrvAddress{u8 address[6];}; struct BtmAudioDevice{BtdrvAddress addr; char name[0xF9];};   // Bluetooth-навушники: у моделі fw < 13, тож лише для компіляції
inline Result btmsysInitialize(){return 1;} inline void btmsysExit(){}
inline Result btmsysGetConnectedAudioDevices(BtmAudioDevice*,s32,s32*n){*n=0;return 1;} inline Result btmsysGetPairedAudioDevices(BtmAudioDevice*,s32,s32*n){*n=0;return 1;}
inline Result btmsysIsConnectingAudioDevice(bool*b){*b=false;return 0;} inline Result btmsysConnectAudioDevice(BtdrvAddress){return 1;}
inline Result setsysInitialize(){return 0;} inline void setsysExit(){} Result setsysGetLockScreenFlag(bool*);
inline Result bpcInitialize(){return 1;} inline void bpcRebootSystem(){} inline void bpcShutdownSystem(){}
Result appletCreateStorage(AppletStorage*,s64); Result appletStorageWrite(AppletStorage*,s64,const void*,size_t); Result appletStorageRead(AppletStorage*,s64,void*,size_t); Result appletStorageGetSize(AppletStorage*,s64*); void appletStorageClose(AppletStorage*);
Result appletCreateApplication(AppletApplication*,u64); inline Result appletApplicationSetUsers(AppletApplication*,AccountUid*,s32,bool){return 0;} inline Result appletApplicationPushLaunchParameter(AppletApplication*,int,AppletStorage*){return 0;}
inline Result appletApplicationCheckRightsEnvironmentAvailable(AppletApplication*,bool*){return 0;} inline Result appletApplicationGetNsRightsEnvironmentHandle(AppletApplication*,u64*){return 0;}
inline Result appletUnlockForeground(){return 0;} Result appletApplicationStart(AppletApplication*); void appletApplicationClose(AppletApplication*); Result appletApplicationRequestForApplicationToGetForeground(AppletApplication*);
inline Result appletApplicationTerminateAllLibraryApplets(AppletApplication*){return 0;} Result appletApplicationRequestExit(AppletApplication*); bool appletApplicationCheckFinished(AppletApplication*); inline Result appletApplicationTerminate(AppletApplication*){return 0;} inline int appletApplicationGetExitReason(AppletApplication*){return 0;}
inline Result appletPopLaunchRequestedApplication(AppletApplication*){return 0;} inline Result appletApplicationGetApplicationId(AppletApplication*,u64* id){*id=0x5678;return 0;}
Result appletCreateLibraryApplet(AppletHolder*,AppletId,LibAppletMode); Result appletHolderStart(AppletHolder*); void appletHolderClose(AppletHolder*); bool appletHolderCheckFinished(AppletHolder*); inline LibAppletExitReason appletHolderGetExitReason(AppletHolder*){return LibAppletExitReason_Normal;}
Result appletHolderRequestExit(AppletHolder*); inline Result appletHolderRequestExitOrTerminate(AppletHolder*,u64){return 0;}
Result appletRequestToGetForeground(); Result appletStartSleepSequence(bool); inline Result appletStartShutdownSequence(){return 0;} inline Result appletStartRebootSequence(){return 0;} inline Result appletInvalidateTransitionLayer(){return 0;}
Result appletGetMessage(u32*); inline void appletProcessMessage(u32){} inline Result appletPopFromGeneralChannel(AppletStorage*){return 1;} inline Result appletApproveToDisplay(){return 0;} inline Result appletSetHandlesRequestToDisplay(bool){return 0;} inline Result appletLoadAndApplyIdlePolicySettings(){return 0;}
struct HidHomeButtonState { u64 sampling_number, buttons; };
inline int simHomeButton=-1;
inline size_t hidGetHomeButtonStates(HidHomeButtonState* state, size_t) {
    if (simHomeButton<0) return 0;
    state->buttons=simHomeButton;
    return 1;
}
inline Result hidsysInitialize(){return 1;} inline Result hidsysActivateHomeButton(){return 0;} inline Result hidsysAcquireHomeButtonEventHandle(Event*,bool){return 1;} inline Result eventWait(Event*,u64){return 1;}
void simLog(const char*,va_list);
