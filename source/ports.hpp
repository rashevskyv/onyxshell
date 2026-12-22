#pragma once
#include <switch.h>

// Сигнали між ядром, меню й оверлеєм: саме під'єднання до служби — і є сигнал, даних не передаємо.
// Нову назву з групи «приймає ядро» треба дописати і в core/onyxcore.json (service_host), інакше sm її не зареєструє (0x1015).
namespace ports {
// приймає onyxoverlay
constexpr const char* PANEL    = "onyx:ov";   // показати панель керування
constexpr const char* POWER    = "onyx:pw";   // показати вікно живлення
constexpr const char* TOAST    = "onyx:nt";   // плашка, текст — у toast.txt
constexpr const char* TRANSFER = "onyx:cp";   // почалась передача через Bridge, стан — у transfer.txt
constexpr const char* QUIET    = "onyx:sl";   // зараз засинаємо: прибрати все своє й відповісти QUIET_OK
constexpr const char* BT_SYNC  = "onyx:bts";  // Automatic Bluetooth volume negotiation
constexpr const char* WOKE     = "onyx:wk";   // прокинулись
constexpr const char* LOCK     = "onyx:lk";   // зараз засинатимемо: чорний екран поверх усього; після WOKE на ньому з'явиться блокування
constexpr const char* LOCK_END = "onyx:lh";   // прибрати його або заслінку: гра чи меню вже на екрані
constexpr const char* COVER    = "onyx:cv";   // плавно накрити екран фоном меню (перехід гра ↔ меню) і відповісти COVERED
constexpr const char* COVER_BLACK = "onyx:ck";   // перед COVER: заслінка чорна, як екран запуску, а не фон меню
constexpr const char* MENU_BG = "onyx:bg";   // меню записало новий фон (lock_bg.hpp): перечитати
// приймає ядро
constexpr const char* HOME_HOLD = "onyx:hh";  // forward system message 21 to the HOME owner
constexpr const char* SLEEP    = "onyx:slp";
constexpr const char* SETTINGS = "onyx:set";
constexpr const char* OFF      = "onyx:off";
constexpr const char* REBOOT   = "onyx:rbt";
constexpr const char* QUIET_OK = "onyx:zz";   // оверлей затих, можна засинати
constexpr const char* COVERED  = "onyx:cd";   // заслінка повністю закрила екран
constexpr const char* UNLOCKED = "onyx:ul";   // на екрані блокування оверлея натиснули тричі

// Чи зареєстрована служба (Atmosphère: sm 65100 AtmosphereHasService). Звичайний smGetService на службу, якої немає,
// не повертає помилку, а вічно чекає, поки вона з'явиться, — наприклад, служб onyxoverlay, коли стоїть стандартний оверлей.
inline Result check(const char* name, bool& present) {
    u8 has = 0;
    const SmServiceName n = smEncodeName(name);
    const Result rc = hosversionAtLeast(12, 0, 0) ? tipcDispatchInOut(smGetServiceSessionTipc(), 65100, n, has)   // з fw 12 sm говорить TIPC
                                                  : serviceDispatchInOut(smGetServiceSession(), 65100, n, has);
    present = R_SUCCEEDED(rc) && has;
    return rc;
}
inline bool exists(const char* name) { bool present = false; return R_SUCCEEDED(check(name, present)) && present; }

// Подати сигнал і не чекати. false — приймати нікому.
// Саме голий дескриптор, без smGetService / serviceClose: ті шлють у сесію запити й чекають, поки інша сторона її прийме.
// Через це двоє, що стукають одне до одного, зависали назавжди, а меню зависало разом із застряглим оверлеєм.
// Закрита сесія лишається в черзі порту, тож сигнал не губиться.
inline bool knock(const char* name) {
    Handle h;
    if (!exists(name) || R_FAILED(smGetServiceOriginal(&h, smEncodeName(name)))) return false;
    svcCloseHandle(h);
    return true;
}

// Приймальний бік
struct Port {
    Handle h = INVALID_HANDLE;
    Result open(const char* name) {
        const Result rc = smRegisterService(&h, smEncodeName(name), false, 4);
        if (R_FAILED(rc)) h = INVALID_HANDLE;
        return rc;
    }
    bool knocked() const {
        if (h == INVALID_HANDLE || R_FAILED(svcWaitSynchronizationSingle(h, 0))) return false;
        Handle session;
        if (R_SUCCEEDED(svcAcceptSession(&session, h))) svcCloseHandle(session);
        return true;
    }
};
}
