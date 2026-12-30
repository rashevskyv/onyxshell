#pragma once
#include <switch.h>
#include <cmath>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <functional>

// Системний шар: усе, що звертається до сервісів консолі. UI про libnx нічого не знає.

namespace sys {

enum class CardChange { None, Inserted, Removed, Error };
bool pollLibrary(CardChange& change);
struct Game {
    bool onCard = false;
    u64 id = 0;
    std::string name, version;
    std::vector<u8> iconJpg;     // сира іконка з гри; текстуру робить UI на головному потоці
    u64 lastPlayed = 0;          // POSIX, 0 — не запускалась
    u64 recordTime = 0;          // LastUpdated запису програми в ns — за ним порядок плиток (як у стоковому меню)
    u64 playMinutes = 0;
    u32 launches = 0;
    u32 languages = 0;
    u8 startupUser = 0;          // NACP StartupUserAccount: 0 — профіль не потрібен
};

// Список ігор вантажиться у фоновому потоці: ns + pdm.
struct GameStamp { u64 id, updated; };
std::string nacpName(NacpStruct& nacp);              // назва мовою системи; стиснений блок назв розпаковує на місці; "" — назви немає
Game gameInfo(u64 id);                              // id, назва й чи просить профіль — гри, якої ще може не бути на плитках
void startLoadingGames(AccountUid user, std::vector<GameStamp> known = {});
std::vector<Game> cachedGames();                    // список з кешу на картці — щоб меню мало ігри з першого кадру (без статистики)
bool gamesReady();
std::vector<Game> takeGames(bool& valid);            // забирає готовий список (один раз після кожного завантаження)
void refreshStats(std::vector<Game>& games, AccountUid user);

struct Power { int percent = 0; bool charging = false; bool charger = false; bool docked = false; };
Power power();

// Акумулятор докладно: psm і мікросхема MAX17050 (лише читання). NAN — значення не прочиталось.
struct Battery {
    float percent = NAN, health = NAN;                      // %
    int charger = -1;                                       // PsmChargerType
    float left = NAN, full = NAN, design = NAN;             // мА·год
    float cycles = NAN, current = NAN, voltage = NAN, temp = NAN;   // цикли, мА (мінус — розряджається), В, °C
    int minutes = -1;                                       // до розрядження
};
Battery battery();

struct Net { bool wifiEnabled = true; bool connected = false; int bars = 0; bool airplane = false; bool headset = false; };   // airplane — Wi-Fi і Bluetooth вимкнені (як «Літак» у панелі); headset — підключені Bluetooth-навушники
Net net();
// Те саме для рядка статусу: останній знімок фонового потоку, без звернень до служб (головний цикл не чекає).
Power powerNow();
Net netNow();
void saveAccent(unsigned rgb);            // колір рамки для onyxoverlay — на SD у фоні

struct Pads {
    bool handheld = true;                 // Joy-Con на консолі — нічого не показуємо
    bool left = false, right = false, pro = false;
    int leftBat = 0, rightBat = 0, proBat = 0;   // 0..4
    bool any() const { return left || right || pro; }
};
Pads pads();

bool  wifiEnabled();    bool  setWifi(bool on);
bool  bluetoothEnabled(); void setBluetooth(bool on);

std::string firmware();
std::string atmosphere();
bool  rebootGoesToPayload();             // є atmosphere/reboot_payload.bin

struct User { AccountUid uid{}; std::string name; std::vector<u8> avatarJpg; };
std::vector<User> users();
AccountUid lastUser();

std::string operationError(const char* stage, Result rc);
std::string deleteGame(u64 id);                  // повністю прибрати гру з консолі (як «Видалити програму» в стандартному меню)
void reboot();
bool powerSequence(bool off);          // ядро запускає системну послідовність; false — ні, і вже зроблено bpc
void shutdown();

bool keyboard(std::string& inout, const char* guide);
Result showControllers();
Result showAlbum();                       // Альбом відкриває саме меню й чекає, поки його закриють (як контролери)
// Поки відкрите системне вікно (клавіатура, Альбом, контролери…), викликається цей «насос» повідомлень;
// якщо він повертає true (натиснуто HOME) — вікно просимо закритися, як у стандартному меню.
void setAppletPump(std::function<bool()> pump);
// Відкрилось / закрилось будь-яке системне вікно меню (з одного місця для всіх вікон)
void setAppletHooks(std::function<void()> opened, std::function<void()> closed);

// ---- налаштування консолі (свої екрани) ----
std::string deviceName();               void setDeviceName(const std::string& n);
struct Sleep { int handheld = 2, console = 0; bool media = false, wakeOnPower = true; };   // плани — як SetSysHandheldSleepPlan / SetSysConsoleSleepPlan
Sleep sleepSettings();                  void setSleepSettings(const Sleep& s);
bool  albumOnSd();                      void setAlbumOnSd(bool sd);
bool  skipUserSelect();                  void setSkipUserSelect(bool on);    // як у стоковому меню: лише коли профіль один
bool  nfcEnabled();                     void setNfc(bool on);
bool  usb3Enabled();                    void setUsb3(bool on);
bool  autoUpdate();                     void setAutoUpdate(bool on);         // автооновлення ігор
bool  autoDownload();                   void setAutoDownload(bool on);       // автозавантаження куплених ігор
bool  infoUpload();                     void setInfoUpload(bool on);         // надсилати дані про консоль
std::vector<u64> languages();           u64 language();                      void setLanguage(u64 code);
std::string languageName(u64 code);
std::string region();
std::string serial();
std::string ssid();                     // "" — не підключено
std::string ipAddress();
std::string macAddress();

// ---- системні вікна, як є ----
bool showNetworkSettings();
bool createUser();
bool editUserName(AccountUid uid);
bool deleteProfile(AccountUid uid);
bool editUserIcon(AccountUid uid);
bool updateControllers();
enum Amiibo { AmiiboOwner, AmiiboErase, AmiiboRestore, AmiiboFormat };
bool showAmiibo(Amiibo what);

// ---- яке HOME-меню запускається ----
// onyxshell як HOME-меню — це atmosphere/contents/0100000000001000/exefs.nsp.
// Вимкнення перейменовує його в exefs.nsp.off: після перезавантаження стартує оригінальне меню.
enum class Home { Shell, Original, NotInstalled };
Home homeState();
bool useOriginalHome();                 // exefs.nsp -> exefs.nsp.off
bool useShellHome();                    // exefs.nsp.off -> exefs.nsp

// ---- сумісність з утилітами на SD ----
u64  overlayCombo();                    // комбінація Ultrahand/Tesla (config/ultrahand|tesla/config.ini), 0 — немає
struct HblKey { u64 key = 0; bool needHeld = false; };   // needHeld — hbmenu відкривається з Альбому лише з утриманою кнопкою
HblKey hblKey();                        // atmosphere/config/override_config.ini, [hbl_config] override_key
std::string keyName(u64 key);

void vibrateTick();
void vibratePress();
void vibrateUpdate();                     // кожен кадр: гасить вібрацію після короткого імпульсу

void init();

void log(const char* fmt, ...);
std::string nroTitle(const char* path);
std::vector<u8> nroIconJpg(const char* path);           // значок (JPEG) із .nro; порожній, якщо його нема
bool nroAssets(FILE* f, u32& size, u8 (&aset)[0x38]);   // розмір програми .nro і заголовок ASET за нею
// Homebrew для бібліотеки: усі .nro у sdmc:/switch і на рівень глибше (як hbmenu / Kefir Hub). Шукаються у фоновому потоці.
struct Nro { std::string path, name, author, version; std::vector<u8> iconJpg; u64 size = 0, mtime = 0; bool same = false, star = false; };   // mtime — дата файлу (для сортування ще не запущених); star — закріплена
// Пошук іде у фоні. Файли з тим самим шляхом і розміром, що в prev, не перечитуються: такий запис повертається
// з same = true і без значка — значок (і вже готову текстуру) інтерфейс бере зі свого старого списку.
// У потік ідуть лише шлях, назва й розмір, без даних значків.
bool canDeleteNro(const Nro& n);
bool deleteNro(const Nro& n);
bool starNro(Nro& n, bool on);              // зірочка — файл «.<назва>.nro.star» поруч: той самий, що в hbmenu і Kefir Hub
void startScanNros(const std::vector<Nro>& prev = {});
bool nrosReady();
std::vector<Nro> takeNros();                // забирає готовий список (відсортований за назвою)
bool launchNro(const char* path);
constexpr u64 kAppSlotId = 0x05A79C42B6E82000ULL;
constexpr u64 kKefirId = 0x05C838DF22834000ULL;
void prepareForwarder();
bool forwarderReady();
void restoreKefir();
bool arm32(const std::string& path);
bool prepareBox(const std::string& path);
bool setAppRequest(const std::string& path, bool* slotConflict=nullptr);
void openLoader();
bool showOverlay();
bool showOverlayPower();                  // вікно живлення onyxoverlay; false — стоїть стоковий оверлей
bool showOverlayTransfer();               // почалась передача Bridge: onyxoverlay читає transfer.txt

// ---- режим заміни HOME-меню (системний аплет) ----
namespace game {
    int  start(u64 id, u8 startupUser, AccountUid user = {});   // user — уже вибраний профіль; 1 — запущено, 0 — скасовано, -1 — помилка
    bool active();                        // гра запущена (на екрані чи призупинена)
    u64  id();
    void resume();                        // повернутися в гру: ядро віддасть їй екран, коли інтерфейс закриється
    void close();                         // закрити гру
    int  poll();                          // -1 — нічого; інакше гра завершилась (код причини)
}
void sleepNow();                          // сон через ядро (меню лишається живим)
void cancelLoading();                     // інтерфейс закривається: обірвати сканування ігор і .nro
void syncLockScreen(bool on);             // системний прапорець екрана блокування = наш перемикач
// Діагностика зависань: stage — де зараз головний цикл; сторож пише в журнал, якщо він стоїть понад 2 с.
void stage(const char* where);
void waiting(const char* where);          // те саме, але далі меню чекає навмисно (вікно, присипляння): сторож мовчить
void slowestStage(const char*& name, float& ms);   // найдовший крок циклу з минулого виклику (і скинути)
void startWatchdog();
void onCore(int core);                    // перенести поточний потік на інше ядро процесора (стандартно всі — на одному з головним)
// Меню стартує на кожен HOME, тож старт міряємо: позначки кроків — одним рядком у журнал, коли показано перший кадр.
void startupMark(const char* step);
void startupDone();
bool popEvent(u32& ev);                   // наступне повідомлення системи від ядра (номери — як у am; 1005/1006 — вимкнути/перезавантажити)
void homeReady();
void parkUntilShown();                    // меню живе, але не на екрані: повертається, коли ядро показує його знову
u64  homeFlags();                         // homeipc::FlagBoot / FlagAfterHomebrew — з чим ядро нас запустило
u64  homeArg();                           // для FlagGameFailed — id гри, для FlagStartFailed — код помилки
bool quitRequested();                     // інтерфейс має закритися (Альбом чи hbmenu відкриються після нас)
}
