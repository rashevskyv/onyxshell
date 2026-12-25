#include "app.hpp"
#include <cstring>

namespace ui {
namespace {
using namespace sys::content;
constexpr auto sd=NcmStorageId_SdCard, user=NcmStorageId_BuiltInUser, card=NcmStorageId_GameCard;
constexpr const char* codes[]={"en-US","en-GB","ja","fr","de","es-419","es","it","nl","fr-CA","pt","ru","ko","zh-Hant","zh-Hans","pt-BR"};
std::string languageLabel(const std::string& code) {
    if (code.empty()) return T("Системна");
    u64 value=0;
    memcpy(&value,code.data(),std::min(sizeof value,code.size()));
    return sys::languageName(value);
}
const char* device(u8 storage) {
    return storage==card ? T("Картридж") : storage==sd ? T("SD-карта") : T("Пам'ять консолі");
}
bool busy(u64 id) { return sys::game::active() && sys::game::id()==id; }
}

void App::showGameOptions(const Tile& tile,Modal m) {
    panel={};
    const auto& g=tile.g;
    panel.id=g.id;
    panel.protectedTitle=isKefirForwarder(g) || g.id==sys::kAppSlotId;
    panel.languages=g.languages;
    panel.version=g.version;
    panel.actions=std::move(m.opts);
    panel.details=inspect(g.id);
    u64 total=0;
    bool known=!panel.details.parts.empty();
    int devices=0;
    for (auto& p:panel.details.parts) {
        total+=p.bytes;
        known&=p.known;
        devices|=1<<p.storage;
    }
    if (known) panel.size=spaceLabel(total);
    for (auto d:{card,sd,user}) if (devices&(1<<d)) {
        if (!panel.location.empty()) panel.location+=" + ";
        panel.location+=d==user ? T("Консоль") : device(d);
    }
    // Компактна картка, як раніше: обкладинка, назва, під нею версія й розмір; склад, пам'ять і мова — пунктами,
    // кожен відкриває свій список
    m.title=g.name;
    m.icon=tile.icon; m.glow=tile.tint; m.hasGlow=true;
    std::string sub;
    for (const std::string& part:{panel.version.empty() ? std::string() : "v"+panel.version,panel.size,panel.location})
        if (!part.empty()) sub+=(sub.empty() ? "" : " · ")+part;
    m.sub=sub;
    panel.language=languageLabel(panel.details.language);
    std::vector<Opt> opts=panel.actions;
    auto at=std::find_if(opts.begin(),opts.end(),[](auto& o){return o.danger;});
    std::vector<Opt> more;
    if (!panel.details.parts.empty())
        more.push_back({T("Склад"),std::to_string(panel.details.parts.size()),false,[this]{ openGameSub(0); }});
    more.push_back({T("Пам’ять"),panel.location,false,[this]{ openGameSub(1); }});
    more.push_back({T("Мова"),panel.language,false,[this]{ openGameSub(2); }});
    if (!panel.protectedTitle && !users.empty()) more.push_back({T("Збереження"),"",false,[this]{ chooseSaves(); }});
    opts.insert(at,more.begin(),more.end());
    m.opts=std::move(opts);
    openModal(std::move(m));
}

// Список розділу (склад, пам'ять, мова) — окремим вікном з тією ж карткою гри; B повертає до опцій
void App::openGameSub(int section) {
    const Tile& t=tiles[view[lv(li)]];
    const char* names[]={T("Склад"),T("Пам’ять"),T("Мова")};
    Modal m=gameModal(&t,names[section]);
    m.sub=t.g.name;
    m.backToOptions=true;
    openModal(std::move(m));
    gameSection(section);
}

void App::gameSection(int section) {
    panel.section=section;
    modalScroll=0;
    modalScrollSnap=true;
    mi=0;
    auto& opts=modal.opts;
    opts.clear();
    auto& d=panel.details;
    panel.language=languageLabel(d.language);
    if (section==0) {
        for (auto p:d.parts) {
            const bool base=p.key.type==NcmContentMetaType_Application;
            const bool patch=p.key.type==NcmContentMetaType_Patch;
            const bool dlc=p.key.type==NcmContentMetaType_AddOnContent;
            std::string label=base ? T("Базова гра") : patch ? T("Оновлення") : dlc ? "DLC" : T("Дані гри");
            if (patch && !panel.version.empty()) label+=" "+panel.version;
            if (dlc || p.key.type==NcmContentMetaType_DataPatch) label+=" "+std::to_string(p.key.id&0xfff);
            std::string hint=device(p.storage);
            if (p.known) hint+=" · "+spaceLabel(p.bytes);
            Opt o{label,hint};
            if (!panel.protectedTitle && p.storage!=card) {
                if (base && !tiles[view[lv(li)]].g.onCard && p.key.id==panel.id) {
                    o.fn=[this]{ confirmDelete(lv(li)); };
                } else if ((patch || dlc) && p.known && p.key.install_type==NcmContentInstallType_Full) {
                    o.hint+=" · "+std::string(T("Видалити"));
                    o.danger=true;
                    o.fn=[this,p,label] {
                        confirmPart(i18n::fmt("Видалити «%s»?",label.c_str()),
                            T("Базова гра й збереження залишаться."),NcmStorageId_None,p);
                    };
                }
            }
            opts.push_back(std::move(o));
        }
        if (opts.empty()) opts.push_back({T("Не вдалося прочитати склад гри")});
    } else if (section==1) {
        for (auto dest:{sd,user}) {
            auto available=dest==sd ? d.freeSD : d.freeUser;
            bool here=false, source=false;
            for (auto& p:d.parts) {
                here|=p.storage==dest;
                source|=p.storage==(dest==sd ? user : sd);
            }
            Opt o{device(dest),available<0 ? T("Недоступно") :
                i18n::fmt("Вільно %s",spaceLabel(available).c_str())};
            if (here && !source) o.hint=T("Зараз тут");
            if (source && available>=0 && !panel.protectedTitle) o.fn=[this,dest] {
                confirmPart(T("Перенести гру?"),i18n::fmt("Місце призначення — %s. Не виймай SD-карту.",device(dest)),dest);
            };
            opts.push_back(std::move(o));
        }
    } else if (section==2) {
        auto add=[&](std::string code) {
            bool chosen=strcasecmp(code.c_str(),d.language.c_str())==0;
            if (chosen) mi=int(opts.size());
            opts.push_back({languageLabel(code),chosen ? T("Вибрано") : "",false,[this,code]{
                if (panel.details.language==code) return;
                if (!setLanguage(panel.id,code)) { notify(T("Не вдалося зберегти мову")); return; }
                panel.details.language=code;
                gameSection(2);
                notify(T("Мова зміниться під час наступного запуску"));
            }});
        };
        add("");
        for (int i=0;i<16;++i)
            if (!panel.languages || (panel.languages&(1u<<i)) || !strcasecmp(d.language.c_str(),codes[i])) add(codes[i]);
    }
}

void App::cancelPart() {
    const int section=panel.section;
    libraryOptions();
    openGameSub(section);
}

void App::confirmPart(const std::string& title,const std::string& sub,NcmStorageId target,Part part) {
    if (busy(panel.id)) { notify(T("Спочатку закрий гру")); return; }
    bool moving=target!=NcmStorageId_None;
    Modal m;
    m.title=title;
    m.sub=ellipsize(modal.title,15,Regular,360)+" · "+sub;
    m.pair=true;
    m.partConfirm=true;
    m.focus=0;
    m.opts={{T("Скасувати"),"",false,[this]{ cancelPart(); }},
        {moving ? T("Перенести") : T("Видалити"),"",!moving,[this,moving,target,part]{
            if (busy(panel.id) || contentWorker.joinable()) { notify(T("Спочатку закрий гру")); return; }
            Modal wait;
            wait.title=moving ? T("Перенесення гри…") : T("Видалення…");
            wait.sub=T("Не вимикай консоль і не виймай SD-карту.");
            openModal(std::move(wait));
            contentWorker=std::thread([this,moving,target,part,id=panel.id,expected=panel.details.parts]{
                contentResult=moving ? sys::content::move(id,target,expected) : sys::content::remove(id,part);
                contentError=sys::content::lastError();
                contentReady=true;
            });
        }}};
    openModal(std::move(m));
}

void App::chooseSaves() {
    if (busy(panel.id)) { notify(T("Спочатку закрий гру")); return; }
    auto pick=[this](int i) {
        if (i<0 || i>=int(users.size()) || tiles[view[lv(li)]].g.id!=panel.id) { closeModal(); return; }
        saveProfile={panel.id,users[i].uid,tiles[view[lv(li)]].g.name,users[i].name};
        saveJob(SaveAction::List,saveProfile);
    };
    if (users.size()==1) pick(0);
    else { openPeople(pick,false); modal.title=T("Вибери профіль"); }
}

void App::saveJob(SaveAction action,saves::Profile p,std::string path) {
    if (busy(p.id) || contentWorker.joinable()) { notify(T("Спочатку закрий гру")); return; }
    stopCopies();
    saveAction=action;
    Modal wait;
    wait.title=T("Обробка збереження…");
    wait.sub=p.user;
    openModal(std::move(wait));
    contentWorker=std::thread([this,action,p=std::move(p),path=std::move(path)] {
        if (action==SaveAction::List) saveCopies=saves::list(p);
        else {
            const bool restoring=action==SaveAction::Restore, ok=restoring ? saves::restore(p,path) : saves::backupGame(p);
            sys::log("save %s %016lX%s: %s",restoring ? "restore" : "copy",p.id,p.shared() ? " shared" : "",ok ? "ok" : "FAILED");
            contentResult=ok ? Status::Done : Status::Failed;
        }
        contentReady=true;
    });
}

void App::saveList() {
    Modal m;
    m.title=T("Збереження");
    m.sub=saveProfile.game+" · "+saveProfile.user;
    m.opts.push_back({T("Створити резервну копію"),"",false,[this]{saveJob(SaveAction::Backup,saveProfile);}});
    for (auto& copy:saveCopies) {
        auto p=saveProfile;
        if (copy.shared()) { p.uid={}; p.user=T("Спільне збереження"); }
        m.opts.push_back({whenText(copy.date)+(copy.shared() ? std::string(" · ")+T("спільна") : ""),T("Відновити"),false,
            [this,p,copy] { confirmRestore(p,copy,[this]{saveList();}); }});
    }
    openModal(std::move(m));
}

void App::confirmRestore(const saves::Profile& p,const saves::Found& copy,std::function<void()> back) {
    Modal ask;
    ask.title=T("Замінити збереження резервною копією?");
    ask.sub=p.game+" · "+p.user+" · "+whenText(copy.date)+" · "+T("Поточний прогрес спершу буде збережено окремо.");
    ask.pair=true; ask.focus=0;
    ask.opts={{T("Скасувати"),"",false,std::move(back)},
        {T("Відновити"),"",true,[this,p,path=copy.path]{saveJob(SaveAction::Restore,p,path);}}};
    openModal(std::move(ask));
}

void App::finishContent() {
    contentWorker.join();
    contentReady=false;
    if (saveAction!=SaveAction::None) {
        auto action=saveAction;
        saveAction=SaveAction::None;
        if (action==SaveAction::List && zone==ZModal) { saveList(); return; }
        if (zone==ZModal) closeModal();
        if (action!=SaveAction::List) invalidateCopies();
        if (zone==ZSet) buildSettings();
        if (action!=SaveAction::List)
            notify(contentResult!=Status::Done ? T("Помилка збереження") :
                action==SaveAction::Restore ? T("Збереження відновлено") : T("Резервну копію створено"));
        return;
    }
    invalidateSizes();
    for (auto& t:tiles) if (t.g.id==panel.id) t.g.recordTime=~u64(0);
    rescanIn=.2f;
    if (zone==ZModal) closeModal();
    switch (contentResult) {
        case Status::Done: notify(panel.section==1 ? T("Гру перенесено") : T("Компонент видалено")); break;
        case Status::Space: notify(T("Недостатньо вільного місця")); break;
        case Status::Changed: notify(T("Склад гри змінився. Спробуй ще раз.")); break;
        case Status::Cleanup: notify(T("Компонент видалено, але частина файлів залишилась")); break;
        case Status::Recovery: notify(T("Не вдалося відновити запис гри")); break;
        case Status::Unverified: notify(sys::operationError("Перенесення не підтверджено",contentError)); break;
        default: notify(sys::operationError(panel.section==1 ? "Помилка перенесення гри" :
                                           "Помилка видалення компонента",contentError)); break;
    }
}

} // namespace ui
