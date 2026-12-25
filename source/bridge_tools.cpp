#include "app.hpp"
#include "bridge.hpp"
#include "bridge_saves.hpp"
#include <charconv>

namespace ui {
namespace {
bool number(const std::string& s, int& value) {
    const auto end=s.data()+s.size();
    const auto r=std::from_chars(s.data(),end,value);
    return r.ec==std::errc{} && r.ptr==end && value>=0;
}
std::string titleId(u64 id) {
    char text[17];
    snprintf(text,sizeof(text),"%016llX",(unsigned long long)id);
    return text;
}
std::string clean(std::string s) {
    for (char& c : s) if ((unsigned char)c<32) c=' ';
    return s;
}
}

bool App::bridgeTools(const std::string& op) {
    auto reject=[](const char* s){bridge::reply(s,false);return true;};
    auto done=[](const std::string& s){bridge::reply(s);return true;};
    if (op=="device") {
        char buf[384];
        snprintf(buf,sizeof(buf),"HOS %s | Atmosphere %s\nBattery %d%% charging=%d docked=%d Wi-Fi=%d\n"
            "Controller batteries (0..4, -1 absent): L=%d R=%d Pro=%d\nNFC=%d USB3=%d HOME=%s",
            sys::firmware().c_str(),sys::atmosphere().c_str(),pw.percent,pw.charging,pw.docked,nt.connected,
            pads.left?pads.leftBat:-1,pads.right?pads.rightBat:-1,pads.pro?pads.proBat:-1,
            sys::nfcEnabled(),sys::usb3Enabled(),sys::homeState()==sys::Home::Shell?"Onyx":"stock");
        std::string s=buf;
        for (auto id : {NcmStorageId_BuiltInUser,NcmStorageId_SdCard}) {
            s64 total=0,free=0;
            if (R_SUCCEEDED(nsGetStorageSize(id,&total,&free)))
                s+=std::string(id==NcmStorageId_SdCard?"\nSD ":"\nInternal ")+std::to_string(free)+" / "+std::to_string(total)+" bytes free";
        }
        return done(s);
    }
    if (op=="inspect") {
        std::string s;
        for (auto& hit : hits) {
            const auto& r=hit.r;
            if (r.y+r.h<=0 || r.y>=720 || r.x+r.w<=0 || r.x>=1280) continue;
            const int i=hit.idx;
            std::string label;
            if (hit.kind==HLib && i>=0 && i<libraryCount())
                label=cardName(cardAt(libTab,i));
            else if (hit.kind==HLibTab && i>=0 && i<tabCount()) label=tabName(i);
            else if (hit.kind==HSetSec && i>=0 && i<int(sets.size())) label=sets[i].name;
            else if (hit.kind==HSetItem && zone==ZSet && i>=0 && i<int(sets[si].items.size())) label=sets[si].items[i].label;
            else if (hit.kind==HTopItem && i>=TopAvatar && i<=TopPower) {
                static const char* const top[TopPower+1]={"Profile","Playing","Update","Tabs","Album","Kefir Hub","Search","Settings","Power"};
                label=top[i];
            } else continue;
            char loc[96];
            snprintf(loc,sizeof(loc),"%d [%d,%d,%d,%d] ",i,int(r.x),int(r.y),int(r.w),int(r.h));
            s+=loc+clean(label)+"\n";
        }
        return done(s.empty()?"No visible controls":s);
    }
    if (op=="profiles") {
        std::string s;
        for (int i=0;i<int(users.size());i++) s+=std::to_string(i)+(i==curUser?" * ":" ")+clean(users[i].name)+"\n";
        return done(s.empty()?"No profiles":s);
    }
    if (op=="library") {
        std::string s;
        for (int idx : libOrd) {
            const auto& g=tiles[view[idx]].g;
            s+=titleId(g.id)+" "+clean(g.name)+"\n";
            if (s.size()>65536) return done(s+"[truncated]");
        }
        for (auto& n : nros) {
            s+="NRO "+clean(n.name)+"\n";
            if (s.size()>65536) return done(s+"[truncated]");
        }
        return done(s.empty()?"Library empty or loading":s);
    }
    if (op=="config") {
        std::string s="accent="+std::to_string(cfg.accent)+" dim="+std::to_string(cfg.dim)+
            " sounds="+std::to_string(cfg.sounds)+" haptics="+std::to_string(cfg.haptics)+
            " sort="+std::to_string(cfg.sort)+" background="+std::to_string(bgDefault());
        for (int i=0;i<int(bgs.size());i++) s+="\n"+std::to_string(i)+" "+clean(bgs[i].name);
        return done(s);
    }
    if (op.starts_with("set ")) {
        auto sep=op.find(' ',4);
        int v;
        if (sep==std::string::npos || !number(op.substr(sep+1),v)) return reject("Expected an integer");
        auto field=op.substr(4,sep-4);
        if (field=="accent" && v<ACCENT_N) cfg.accent=v;
        else if (field=="dim" && v<=90) cfg.dim=v;
        else if (field=="sounds" && v<=1) {cfg.sounds=v;snd::setEnabled(cfg.sounds);}
        else if (field=="haptics" && v<=1) cfg.haptics=v;
        else if (field=="background" && v<int(bgs.size())) applyBg(v);
        else if (field=="sort" && v<3) {
            cfg.sort=v;rebuildView();li=0;allCur=0;libScrollTab[TabAll]=0;syncSelection();
            if (libTab==TabAll) libScroll=0;
        } else return reject("Unsupported setting or value");
        markDirty();
        if (zone==ZSet) buildSettings();
        return done("OK");
    }
    if (op.starts_with("view ")) {
        if (op=="view home") goMainTab(false);
        else if (op=="view games" || op=="view homebrew") {
            zone=ZLib;
            setLibTab(op=="view games"?TabAll:TabHb);
        } else if (op=="view settings") openSettingsAt(0);
        else if (op=="view test") { openSettingsAt(0); openTest(); }
        else return reject("Unknown view");
        hits.clear();hintHits.clear();
        return done("OK");
    }
    if (op.starts_with("scroll ")) {
        int pct;
        if (zone!=ZLib || !number(op.substr(7),pct) || pct>100) return reject("Open the library and specify 0..100");
        const LibraryScroll bar(libraryCount());
        libScroll=bar.limit*(pct*.01f);
        int& cur=cursorFor(libTab);
        using L=LibraryScroll;                                // екранами visibleIndex іде щонайбільше на сусідній, як свайп
        if (L::horizontal && L::rows>1) cur=std::clamp(int(std::lround(libScroll/L::pageW))*L::perPage(),0,std::max(0,libraryCount()-1));
        else cur=bar.visibleIndex(cur,libScroll);
        syncSelection();
        libBarTime=1.15f;
        return done("OK");
    }
    if (op.starts_with("card ")) {
        if (op=="card close" && sys::game::active()) {
            askCloseGame();
            modal.focus=mi=0;
            return done("Confirm closing on Switch");
        }
        if (zone!=ZLib || !libraryCount()) return reject("Select a library item first");
        const int index=cursorFor(libTab);
        if (index<0 || index>=libraryCount()) return reject("No focused card");
        if (op=="card options") {libraryOptions(); return done("Choose an option on Switch");}
        if (op!="card open" && !(op=="card applet" && homebrewSelected() && !libraryActive()))
            return reject("Action not available");
        const auto name=cardName(cardAt(libTab,index));
        const auto path=homebrewSelected()?nros[hi].path:std::string{};
        const bool applet=op=="card applet";
        Modal m{"Onyx Bridge",name,{}};
        m.pair=true; m.focus=0;
        m.opts={{T("Скасувати"),"",false,[this]{closeModal();}},
                {applet?T("Як аплет"):T("Запустити"),"",false,[this,path,applet]{
                    closeModal();
                    if (applet) openNro(path,true);
                    else press(HidNpadButton_A);
                }}};
        openModal(std::move(m));
        return done("Confirm launch on Switch");
    }
    if (!(op.starts_with("profile ") || op.starts_with("system ") || op.starts_with("save "))) return false;
    if (sys::game::active()) return reject("Close the running game first");
    auto confirm=[&](std::string text,std::function<void()> fn){
        Modal m{"Onyx Bridge",std::move(text),{}};
        m.pair=true; m.focus=0;
        m.opts={{T("Скасувати"),"",false,[this]{closeModal();}},
                {T("Підтвердити"),"",false,[this,fn=std::move(fn)]{
                    closeModal();
                    if (!cfg.developer || !bridge::active() || sys::game::active()) return;
                    fn();
                }}};
        openModal(std::move(m));
        return done("Awaiting local confirmation on Switch");
    };
    if (op=="system stock" || op=="system onyx") {
        const bool original=op=="system stock";
        if (sys::homeState()!=(original?sys::Home::Shell:sys::Home::Original)) return reject("HOME mode already selected or unavailable");
        confirmHomeSwitch(original);
        modal.focus=mi=0;
        return done("Confirm HOME change and reboot on Switch");
    }
    if (op=="system nfc_on" || op=="system nfc_off" || op=="system usb3_on" || op=="system usb3_off") {
        bool usb=op.starts_with("system usb3"), on=op.ends_with("_on");
        std::string label=usb?T("USB 3.0 у доку"):"NFC";
        return confirm(label+" · "+(on?T("Увімкнути"):T("Вимкнути")),[this,usb,on]{
            if (usb) sys::setUsb3(on); else sys::setNfc(on);
            if (zone==ZSet) buildSettings();
        });
    }
    if (op=="profile create") return confirm(T("Додати профіль"),[this]{
        sys::createUser(); reloadUsers(); if (zone==ZSet) buildSettings();
    });
    const auto sep=op.rfind(' ');
    int i;
    if (sep==std::string::npos || !number(op.substr(sep+1),i) || i>=int(users.size())) return reject("Unknown profile");
    auto verb=op.substr(0,sep);
    auto uid=users[i].uid;
    auto name=users[i].name;
    if (verb=="profile delete") {
        if (users.size()<2 || !accountUidIsValid(&uid)) return reject("Cannot delete this profile");
        removeProfile(uid,name);
        return done("Confirm and type the name on Switch");
    }
    if (verb=="profile name" || verb=="profile avatar") {
        const bool avatar=verb=="profile avatar";
        return confirm(name+" · "+(avatar?T("Змінити аватар"):T("Змінити ім'я")),[this,uid,avatar]{
            if (avatar) sys::editUserIcon(uid); else sys::editUserName(uid);
            reloadUsers(); if (zone==ZSet) buildSettings();
        });
    }
    if (verb.starts_with("save ")) {
        for (int idx : libOrd) {
            const auto& game=tiles[view[idx]].g;
            if (isKefirForwarder(game) || game.id==sys::kAppSlotId) continue;
            bool restore=verb=="save restore "+titleId(game.id);
            if (!restore && verb!="save backup "+titleId(game.id)) continue;
            const auto msg=restore?T("Замінити збереження резервною копією?"):T("Створити резервну копію збереження?");
            return confirm(std::string(msg)+" "+game.name+" · "+name,[this,uid,id=game.id,restore]{
                stopCopies();
                if (bridge::startSave(id,uid,restore)) {
                    bridgeResult="busy";
                    notify(T("Обробка збереження…"));
                } else { bridgeResult="failed"; notify(T("Помилка збереження")); }
            });
        }
    }
    return reject("Unknown action or title");
}
} // namespace ui
