#pragma once
// Повідомлення між ядром (HOME-процес) і меню — двома потоками одного процесу; черги — uiport.cpp.
#include <switch.h>

namespace homeipc {
enum Kind : u32 {
    // система -> інтерфейс
    Init       = 1,     // a: id запущеної гри (0 — немає), b: прапорці, c: для FlagGameFailed — id гри, для FlagStartFailed — код помилки
    AmEvent    = 2,     // a: повідомлення am (1, 2, 20, 21, 22, 23, 24, 26), 1005 вимкнути / 1006 перезавантажити,
                        //    від onyxoverlay: 1010 відкрити налаштування, 1011 меню живлення; 1013 — екран накрито, можна закриватись
    GameExited = 3,     // a: id гри, b: причина
    Reply      = 4,     // a: результат команди
    // інтерфейс -> система
    Ready      = 10,
    StartGame  = 11,    // a: id, b/c: профіль (AccountUid); відповідь > 0 — створено; далі як ResumeGame: подія 1013, закриття, старт
    ResumeGame = 12,    // ядро накриває екран і відповідає подією 1013 — тоді інтерфейс закривається, і ядро повертає екран грі
    CloseGame  = 13,
    Sleep      = 15,    // присипити консоль; інтерфейс лишається живим весь сон
    OpenNetwork = 18,   // системний вибір мережі після закриття інтерфейсу
    Leaving    = 17,    // меню завмирає, і ядро відкриває onyxloader з .nro із LAUNCH_REQUEST
    Power      = 19,    // a: 0 перезавантажити, 1 вимкнути — системною послідовністю, як стандартне меню; відповідь 1 — почалась
};
enum : u64 { FlagBoot = 1, FlagAfterHomebrew = 2, FlagAfterNetwork = 4, FlagNetworkError = 8,
              FlagFromGame = 16,      // HOME у грі: гра призупинена, виділити її
              FlagLock = 32,          // після сну з гри: екран блокування, за ним — назад у гру
              FlagGameFailed = 64, FlagStartFailed = 128,
              FlagOpenSettings = 256,
              FlagUnderLock = 1024,   // меню стартує під екраном блокування onyxoverlay: без звуку   // з панелі onyxoverlay поверх гри
              FlagLaunchRequest = 2048 }; // програма попросила запустити гру; c у Init — її id
struct Msg { u32 kind = 0; u64 a = 0, b = 0, c = 0; };
constexpr const char* UI_NRO = "sdmc:/config/onyxshell/onyxshell.nro";
constexpr const char* LAUNCH_REQUEST = "sdmc:/config/onyxshell/launch.txt";   // меню пише, який .nro запустити; читають ядро й onyxloader
}
