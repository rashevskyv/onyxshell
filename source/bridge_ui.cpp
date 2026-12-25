#include "app.hpp"
#include "bridge.hpp"
#include "bridge_saves.hpp"

namespace ui {

void App::bridgeInput(float dt) {
    if (bridgePrompt) {
        const bool visible=zone==ZModal && modal.promptId==bridgePrompt;
        if (!visible || bridge::approvalId()!=bridgePrompt) {
            if (visible) closeModal();
            bridge::resolve(bridgePrompt,"Cancelled",false);
            bridgePrompt=0;
        }
    }
    if (bridge::pairedNow()) {
        if (cfg.bridgeTrust) { cfg.bridgeTrust = false; bridge::trust(false); markDirty(); }   // дозвіл давали попередньому ПК, а не цьому
        if (zone == ZSet) buildSettings();
        notify(T("ПК підключено"));
    }
    if (bridge::pairing()) {
        if (zone != ZSet || sets[si].icon != icons::Developer) bridge::cancelPair();
        if (!bridge::take().empty()) bridge::reply("Pairing in progress",false);
        return;
    }
    ++frameCount;
    frameWindow += dt;
    if (frameWindow >= 1.f) {
        bridgeFps = frameCount / frameWindow;
        frameWindow = 0;
        frameCount = 0;
    }
    const auto op = bridge::take();
    if (op.empty()) return;
    if (op == "status") {
        u64 limit = 0, used = 0;
        svcGetInfo(&limit, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        const char* screen = zone == ZLib ? (collOf(libTab) >= 0 ? "collection" : libTab == TabHb ? "homebrew" : libTab == TabAll ? "games" : "recent") :
            zone == ZSet ? "settings" : zone == ZModal ? "dialog" : zone == ZTop ? "top bar" : zone == ZTest ? "controller test" : "other";
        char buf[384];
        snprintf(buf, sizeof(buf), "{\"version\":\"%s\",\"build\":\"%s\",\"screen\":\"%s\","
            "\"focus\":%d,\"items\":%d,\"scroll_px\":%.1f,\"fps\":%.1f,"
            "\"used_bytes\":%llu,\"limit_bytes\":%llu,\"game_active\":%s,\"save_job\":\"%s\"}",
            NXS_VERSION, NXS_BUILT, screen,
            zone == ZLib ? cursorFor(libTab) : zone == ZSet ? (setInItems ? sj : si) : zone == ZTop ? topSel : -1,
            zone == ZLib ? libraryCount() : -1,
            zone == ZLib ? libScroll : zone == ZSet ? setScroll : 0.f, bridgeFps,
            (unsigned long long)used, (unsigned long long)limit, sys::game::active() ? "true" : "false", bridgeResult.c_str());
        bridge::reply(buf);
        return;
    }
    const bool restart = op == "restart" || op == "system reboot";
    // За екрана блокування — лише файли, збірка й перезавантаження; меню з ПК не розблокувати
    if (zone == ZLock && !restart && op != "files_ready" && op != "can_update" && !op.starts_with("update ")) {
        bridge::reply("Unlock the HOME screen first", false);
        return;
    }
    // Never capture pairing codes or confirm any dialog from a remote input.
    if (zone == ZModal || modalA > .001f || pending || touching || bridge::saveBusy()) {
        bridge::reply("Wait for the foreground UI, dialog or gesture", false);
        return;
    }
    if (op == "screen") {
        captureFrame = true;
        return;
    }
    if (calBusy() && op != "key b") {                           // інша сторінка чи вікно обірвали б калібрування стіка
        bridge::reply("Finish the stick calibration on the Switch first", false);
        return;
    }
    if (!restart && (bridgeDiagnostics(op) || bridgeTools(op))) return;
    if (op.starts_with("key ")) {
        u64 key = 0;
        if (op == "key up") key = HidNpadButton_Up;
        if (op == "key down") key = HidNpadButton_Down;
        if (op == "key left") key = HidNpadButton_Left;
        if (op == "key right") key = HidNpadButton_Right;
        if (op == "key l") key = HidNpadButton_L;
        if (op == "key r") key = HidNpadButton_R;
        if (op == "key b") key = HidNpadButton_B;
        if (op == "key a" && ((zone == ZTop && topSel == TopSettings) ||
                             (zone == ZSet && !setInItems))) key = HidNpadButton_A;
        if (!key || (zone == ZTest && key != HidNpadButton_B) || (sliding() && (key == HidNpadButton_Left || key == HidNpadButton_Right))) {
            bridge::reply("Only menu navigation is allowed",false);
            return;
        }
        press(key);
        bridge::reply("OK");
        return;
    }
    const bool update = op.starts_with("update ");
    if (!update && !restart && op != "can_update") {
        bridge::reply("Unknown command",false);
        return;
    }
    if (sys::game::active() || (!restart && bridge::updatePending())) {
        bridge::reply("Close the game or apply the pending update first", false);
        return;
    }
    if (op == "can_update") { bridge::reply("OK"); return; }
    const std::string hash = update ? op.substr(7) : "";
    // Меню живе в HOME-процесі, а його не перезапустити окремо: і нова збірка, і перезапуск — це перезавантаження консолі
    if (cfg.bridgeTrust) {
        if (update && !bridge::applyBuild()) {
            bridge::dropBuild();
            bridge::reply("Could not install the build", false);
            return;
        }
        later([this] { powerDown(false); }, .7f);             // спершу відповідь має дійти до ПК
        bridge::reply("Rebooting " + hash);
        return;
    }
    Modal m{update ? T("Застосувати збірку з ПК?") : T("Перезавантажити консоль?"),
            update ? T("Консоль перезавантажиться") + std::string(" · SHA-256 ") + hash.substr(0,16) : "Onyx Bridge", {}};
    m.pair = true;
    m.focus = 0;
    m.opts = {
        {T("Скасувати"), "", false, [this,update] {
            if (update) bridge::dropBuild();
            closeModal();
        }},
        {T("Перезавантажити"), "", false, [this,update] {
            closeModal();
            if (sys::game::active() || (update && !bridge::applyBuild())) {
                notify(T("Не вдалося оновити оболонку"));
                return;
            }
            powerDown(false);
        }}
    };
    openModal(std::move(m));
    bridge::reply("Awaiting local confirmation on Switch " + hash);
}
} // namespace ui
