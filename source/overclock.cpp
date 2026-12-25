#include "overclock.hpp"
#include "ports.hpp"
#include "sys.hpp"
#include <atomic>
#include <mutex>
#include <optional>
#include <switch.h>
#include <thread>
#include <unistd.h>

namespace overclock {
namespace {
constexpr char NAME[] = "sys:clk";
// Версія команд: 4 — оригінальний sys-clk 2.x, 5 — збірка Kefir. Ці три команди в них однакові (звірено з файлом Kefir).
constexpr u32 GET_API = 0, GET_CONTEXT = 2, SET_ENABLED = 7;   // common/include/sysclk/ipc.h

std::atomic<State> known{ Unknown };
std::atomic<bool> fresh{ false };
std::mutex mx;
bool working = false;              // під mx
std::thread worker;                // під mx; detach у libnx немає — std::thread::detach() обриває програму
std::optional<bool> want;          // під mx: ще не передане sys-clk

// want порожній — лише спитати. nullopt — sys-clk немає або він інший.
std::optional<bool> talk(std::optional<bool> on) {
    Service s{};
    if (!ports::exists(NAME) || R_FAILED(smGetService(&s, NAME))) return {};
    u32 api = 0;
    u8 enabled = 0;                // у відповіді це перший байт стану, решта не потрібна
    Result rc = serviceDispatchOut(&s, GET_API, api);
    const bool same = api == 4 || api == 5;
    if (R_SUCCEEDED(rc) && same) {
        if (on) { enabled = *on; rc = serviceDispatchIn(&s, SET_ENABLED, enabled); }
        else rc = serviceDispatchOut(&s, GET_CONTEXT, enabled);
    }
    serviceClose(&s);
    if (R_SUCCEEDED(rc) && same) return enabled != 0;
    sys::log("overclock: sys-clk version %u, result 0x%X", api, rc);
    return {};
}

void work(int seconds) {           // seconds — скільки чекати, поки sys-clk запуститься
    sys::onCore(1);
    for (;;) {
        std::optional<bool> on;
        { std::lock_guard lock(mx); on = want; want.reset(); }
        auto now = talk(on);
        for (int i = 0; !now && i < seconds; i++) { svcSleepThread(1'000'000'000LL); now = talk(on); }
        if (on) sys::log("overclock: %s -> %s", *on ? "on" : "off", now ? "ok" : "sys-clk not available");
        std::lock_guard lock(mx);
        if (want) continue;        // перемкнули ще раз, поки говорили
        known = now ? *now ? On : Off : access("sdmc:/config/oc", F_OK) == 0 && access("sdmc:/atmosphere/kips/kefir.kip", F_OK) != 0 ? Removed : Absent;
        fresh = true;
        working = false;
        return;
    }
}
void launch(std::optional<bool> on, int seconds = 0) {
    std::lock_guard lock(mx);
    if (on) want = on;
    if (working) return;
    if (worker.joinable()) worker.join();   // минула робота вже скінчилась: working знято
    working = true;
    worker = std::thread(work, seconds);
}
}

void start(bool on) { if (!on) launch(false, 60); }
void refresh() { launch({}); }
void set(bool on) { known = on ? On : Off; launch(on); }
State state() { return known; }
bool changed() { return fresh.exchange(false); }
}
