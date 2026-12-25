// Резервні копії збережень: розділ налаштувань, автокопії після закриття гри, копії всіх ігор.
#include "app.hpp"
#include "dates.hpp"
#include "save_index.hpp"
#include <algorithm>

namespace ui {
namespace {
constexpr int DAYS[]={1,3,7};

std::string plural(int n,const char* one,const char* few,const char* many) {
    if (i18n::get()!=0) return i18n::fmt(n==1 ? one : many,n);
    const int d=n%10, h=n%100;
    return i18n::fmt(d==1 && h!=11 ? one : d>=2 && d<=4 && (h<12 || h>14) ? few : many,n);
}
std::string copiesText(int n) { return plural(n,"%d копія","%d копії","%d копій"); }

}

std::string whenText(const std::string& d) {                 // РРРРММДДггххсс → «24 грудня, 01:13»
    const int month=std::clamp(atoi(d.substr(4,2).c_str()),1,12), day=atoi(d.substr(6,2).c_str());
    std::string s=dates::line(i18n::tr,-1,month,day);
    const time_t now=time(nullptr);
    tm t{};
    if (localtime_r(&now,&t) && atoi(d.substr(0,4).c_str())!=t.tm_year+1900) s+=" "+d.substr(0,4);
    return s+", "+d.substr(8,2)+":"+d.substr(10,2);
}
namespace {
std::string sourceText(const saves::Found& f) {
    const char* who=f.source==saves::Source::Onyx ? "Onyx Shell" : f.source==saves::Source::Dbi ? "DBI" :
        f.source==saves::Source::KefirAuto ? "Kefir Hub" : T("Kefir Hub або DBI");
    return std::string(who)+(f.automatic ? std::string(" · ")+T("авто") : "")+(f.broken ? std::string(" · ")+T("пошкоджена") : "");
}
SetItem item(SetKind kind,std::string label,std::string value,std::function<void(int)> fn={}) {
    SetItem it{kind,std::move(label),std::move(value)};
    it.change=std::move(fn);
    return it;
}
}

// ---------- робота у фоні ----------

// Копії іграм `ids`; every — натиснули «Зробити копії зараз». Гру, що запущена, не чіпаємо: її збереження зайняте.
void App::startCopies(const std::set<u64>& ids,bool every) {
    if (copyWorker.joinable()) return;
    std::vector<std::pair<u64,std::string>> games;
    for (const u64 id:ids) {
        if (sys::game::active() && sys::game::id()==id) continue;
        if (const Tile* t=tileOf(id); isRealGame(t)) games.push_back({id,t->g.name});
    }
    if (games.empty()) return;
    std::vector<std::pair<AccountUid,std::string>> people;
    for (const auto& u:users) people.push_back({u.uid,u.name});
    copyStop=copyDone=copySpace=false; copyEvery=every;
    copyAt=copyTotal=copyMade=copyShown=0; copyFailed.clear();
    copyWorker=std::thread([this,games=std::move(games),people=std::move(people),days=every ? 0 : cfg.saveDays] {
        sys::onCore(1);
        copyGames(games,people,days);
        copyDone=true;
    });
}

void App::copyGames(const std::vector<std::pair<u64,std::string>>& games,const std::vector<std::pair<AccountUid,std::string>>& people,int days) {
    std::vector<std::vector<saves::Profile>> jobs(games.size());              // за грою: лише збереження, які справді є
    const auto refs=saves::consoleSaves();
    for (size_t i=0;i<games.size();++i)
        for (const auto& r:refs) if (r.game==games[i].first) {
            if (!accountUidIsValid(&r.user)) { jobs[i].push_back({r.game,{},games[i].second,"",r.save}); copyTotal++; }
            for (const auto& [uid,name]:people) if (sameUser(uid,r.user)) { jobs[i].push_back({r.game,uid,games[i].second,name,r.save}); copyTotal++; }
        }
    for (size_t i=0;i<games.size();++i) {
        for (const auto& p:jobs[i]) {
            const auto made=saves::copy(p,days,copyStop);
            if (made==saves::Made::Stopped) return;                           // гра лишається в боргу
            if (made==saves::Made::Space) { copySpace=true; return; }
            if (made==saves::Made::Copied) copyMade++;
            if (made==saves::Made::Failed && copyFailed.empty()) copyFailed=p.game;
            if (made!=saves::Made::Unchanged) sys::log("save copy %016lX: %s",p.id,made==saves::Made::Copied ? "ok" : made==saves::Made::NoSave ? "empty" : "FAILED");
            copyAt++;
        }
        copyPaid.push_back(games[i].first);
    }
}

// Перед запуском гри, сном, вимкненням і всім, що саме відкриває збереження. Чекає щонайбільше один блок запису.
void App::stopCopies() {
    if (!copyWorker.joinable()) return;
    copyStop=true;
    finishCopies();
}

void App::finishCopies() {
    copyWorker.join();
    for (const u64 id:copyPaid) if (savesDue.erase(id)) saves::setDue(id,false);
    copyPaid.clear();
    if (copyMade) invalidateCopies();
    if (copySpace) {
        savesDue.clear();                                    // не нагадувати щосекунди: спробує після наступної гри чи ввімкнення
        notify(T("Мало місця на SD-карті: копію збережень не зроблено"));
    } else if (!copyFailed.empty()) notify(i18n::fmt("Не вдалося скопіювати збереження «%s»",copyFailed.c_str()));
    else if (copyEvery && !copyStop) notify(copyMade ? i18n::fmt("Нових копій: %d",int(copyMade)) : std::string(T("Усі збереження вже скопійовано")));
    copyIdle=0;
}

void App::markSaveDue(u64 id) {
    if (!cfg.saveCopies || id==sys::kAppSlotId || saves::excluded(id)) return;
    if (savesDue.insert(id).second) saves::setDue(id,true);
}

void App::copiesTick(float dt) {
    const bool page=onCopiesPage();
    if (copyWorker.joinable()) {
        if (copyDone) { finishCopies(); if (page) buildSettings(); }
        else if (page && copyEvery && copyButton>=0 && copyAt!=copyShown) {      // лише число в рядку, без перебудови сторінки
            copyShown=copyAt;
            sets[si].items[copyButton].value=copyProgress();
        }
    } else if (cfg.saveCopies && !savesDue.empty() && !sys::game::active() && !contentWorker.joinable() && !bridge::saveBusy() && !resuming) {
        if ((copyIdle+=dt)>3) { copyIdle=0; startCopies(savesDue,false); }   // одразу після гри часто запускають іншу
    } else copyIdle=0;

    if (scanWorker.joinable() && scanDone) {
        scanWorker.join();
        if (!scanStop) { copies=std::move(scanResult); savedGames=std::move(scanGames); copiesValid=true; }
        if (page) { buildSettings(); hits.clear(); }
    }
}

bool App::onCopiesPage() const {
    return (zone==ZSet || (zone==ZModal && beforeModal==ZSet)) && si<int(sets.size()) && sets[si].icon==icons::Backup;
}

void App::invalidateCopies() {
    copiesValid=false;
    if (scanWorker.joinable()) scanStop=true;                // застарілий підсумок не беремо
}

void App::scanCopies() {
    if (copiesValid || scanWorker.joinable()) return;
    scanStop=scanDone=false;
    scanWorker=std::thread([this,before=copies] {
        sys::onCore(1);
        scanGames.clear();
        for (const auto& r:saves::consoleSaves()) scanGames.insert(r.game);
        scanResult=saves::all(scanStop,before);
        scanDone=true;
    });
}

// ---------- розділ ----------

// Кнопка «зробити копію»: усім іграм на головній сторінці, одній — на її власній. Поки копіює — зупиняє.
void App::copyNowItem(SetSection& s,const char* label,std::set<u64> ids) {
    const bool working=copyWorker.joinable() && copyEvery;
    copyButton=int(s.items.size());
    s.items.push_back(item(SAction,working ? T("Зупинити копіювання") : label,working ? copyProgress() : "",[this,ids=std::move(ids)](int) {
        if (copyWorker.joinable() && copyEvery) { stopCopies(); return; }
        if (sys::game::active() && ids.size()==1 && ids.count(sys::game::id())) { notify(T("Спочатку закрий гру")); return; }
        stopCopies();                                        // автокопія поступається: зроблять її пізніше
        startCopies(ids,true);
    }));
}

void App::copiesItems(SetSection& s) {
    scanCopies();
    copyButton=-1;
    if (copyGame) { gameCopiesItems(s); return; }

    auto on=item(SToggle,T("Автокопії збережень"),"",[this](int) {
        cfg.saveCopies=!cfg.saveCopies; markDirty();
        if (!cfg.saveCopies) { if (!copyEvery) stopCopies(); for (const u64 id:savesDue) saves::setDue(id,false); savesDue.clear(); }
        else if (sys::game::active()) markSaveDue(sys::game::id());
    });
    on.on=cfg.saveCopies;
    on.sub=T("Після закриття гри, якщо збереження змінилося");
    s.items.push_back(std::move(on));
    if (cfg.saveCopies) {
        int cur=1;
        std::vector<std::string> labels;
        for (int i=0;i<3;++i) { if (DAYS[i]==cfg.saveDays) cur=i; labels.push_back(plural(DAYS[i],"%d день","%d дні","%d днів")); }
        auto days=item(SChoice,T("Зберігати на гру"),labels[cur],[this,cur](int d) { cfg.saveDays=DAYS[((cur+d)%3+3)%3]; markDirty(); });
        days.opts=labels; days.cur=cur;
        days.sub=T("Останні дні, коли в неї грали: по копії на день");
        s.items.push_back(std::move(days));
    }
    std::set<u64> all;
    for (const auto& t:tiles) if (t.g.id!=sys::kAppSlotId) all.insert(t.g.id);
    copyNowItem(s,T("Зробити копії зараз"),all);
    s.items.back().cardEnd=true;

    struct Group { u64 id=0, size=0; int n=0; std::string folder; };
    std::vector<Group> games;
    u64 own=0, other=0;
    for (const auto& f:copies) {
        (f.source==saves::Source::Onyx ? own : other)+=f.size;
        auto it=std::find_if(games.begin(),games.end(),[&](const Group& g){return g.id==f.game;});
        if (it==games.end()) { games.push_back({f.game,0,0,f.folder}); it=games.end()-1; }
        it->size+=f.size; it->n++;
    }
    auto size=[&](u64 bytes) { return copiesValid || !copies.empty() ? spaceLabel(bytes) : std::string("…"); };
    s.items.push_back(item(SInfo,T("Усього"),size(own+other)+(copies.empty() ? "" : " · "+copiesText(int(copies.size())))));
    s.items.back().above=T("Місце на SD-карті");
    s.items.push_back(item(SInfo,"Onyx Shell",size(own)));
    s.items.push_back(item(SInfo,T("Kefir Hub і DBI"),size(other)));
    s.items.back().cardEnd=true;

    for (const u64 id:savedGames)                            // ще без копій: щоб зробити першу
        if (const Tile* t=tileOf(id); isRealGame(t) &&
            std::none_of(games.begin(),games.end(),[&](const Group& g){return g.id==id;})) games.push_back({id,0,0,t->g.name});
    if (games.empty()) { if (copiesValid) s.items.push_back(item(SInfo,T("Копій ще немає"),"")); return; }
    std::stable_sort(games.begin(),games.end(),[](const Group& a,const Group& b){return a.size>b.size;});
    const size_t first=s.items.size();
    for (const auto& g:games) {
        const Tile* t=tileOf(g.id);
        auto it=item(SAction,t && !t->g.name.empty() ? t->g.name : g.folder,g.n ? spaceLabel(g.size) : "",[this,id=g.id](int) { openGameCopies(id); });
        it.sub=g.n ? copiesText(g.n) : std::string(T("Копій ще немає"));
        it.game=g.id;
        s.items.push_back(std::move(it));
    }
    s.items[first].above=T("Ігри");
}

void App::openGameCopies(u64 id) {
    copyGame=id; copyRow=sj;
    settingsSwipe={}; setBar={}; setScroll=0;
    buildSettings();
    const auto& items=sets[si].items;                         // кнопка копії, а в гри, якої вже немає, — перша копія
    sj=int(std::find_if(items.begin(),items.end(),[](const SetItem& i){return i.kind==SAction;})-items.begin());
    if (sj==int(items.size())) sj=0;
}

void App::closeGameCopies() {
    copyGame=0; sj=copyRow;
    settingsSwipe={};
    buildSettings();
}

void App::gameCopiesItems(SetSection& s) {
    const u64 id=copyGame;
    const Tile* t=tileOf(id);
    std::vector<const saves::Found*> mine;
    u64 total=0;
    for (const auto& f:copies) if (f.game==id) { mine.push_back(&f); total+=f.size; }
    s.title=t && !t->g.name.empty() ? t->g.name : mine.empty() ? std::string(T("Резервні копії")) : mine[0]->folder;
    if (cfg.saveCopies) {
        auto on=item(SToggle,T("Автокопії цієї гри"),"",[this,id](int) {
            const bool off=!saves::excluded(id);
            saves::setExcluded(id,off);
            if (!off) { if (sys::game::active() && sys::game::id()==id) markSaveDue(id); return; }
            if (!copyEvery) stopCopies();
            if (savesDue.erase(id)) saves::setDue(id,false);
        });
        on.on=!saves::excluded(id);
        s.items.push_back(std::move(on));
    }
    if (isRealGame(t) && savedGames.count(id)) copyNowItem(s,T("Зробити копію"),{id});
    s.items.push_back(item(SInfo,T("Усього"),mine.empty() ? "—" : spaceLabel(total)+" · "+copiesText(int(mine.size()))));
    s.items.back().cardEnd=true;
    if (mine.empty()) return;
    const size_t first=s.items.size();
    for (const auto* f:mine) {
        auto it=item(SAction,whenText(f->date),spaceLabel(f->size),[this,f=*f](int) { openCopy(f); });
        it.sub=sourceText(*f);
        if (f->shared()) it.sub+=std::string(" · ")+T("спільна");
        else if (users.size()>1) for (const auto& u:users) if (sameUser(u.uid,f->user)) it.sub+=" · "+u.name;
        s.items.push_back(std::move(it));
    }
    s.items[first].above=T("Копії");
    s.items.back().cardEnd=true;
    auto drop=item(SCommand,T("Видалити всі копії гри"),"",[this,id,total](int) {
        std::vector<std::string> paths;
        for (const auto& f:copies) if (f.game==id) paths.push_back(f.path);
        confirmDropCopies(T("Видалити всі копії?"),copiesText(int(paths.size()))+" · "+spaceLabel(total),paths);
    });
    drop.danger=true;
    s.items.push_back(std::move(drop));
}

void App::openCopy(const saves::Found& f) {
    Modal m=gameModal(tileOf(f.game),whenText(f.date));
    m.sub=sourceText(f)+" · "+spaceLabel(f.size);
    const sys::User* owner=nullptr;
    for (const auto& u:users) if (sameUser(u.uid,f.user)) owner=&u;
    const bool shared=f.shared() && f.known;
    if ((owner || shared) && !f.broken) {
        saves::Profile p{f.game,f.user,sets[si].title,shared ? T("Спільне збереження") : owner->name};
        m.opts.push_back({T("Відновити"),"",false,[this,p,f] {
            if (sys::game::active() && sys::game::id()==p.id) { closeModal(); notify(T("Спочатку закрий гру")); return; }
            confirmRestore(p,f,[this]{closeModal();});
        }});
    } else if (!f.broken) m.sub+=". "+std::string(f.known ? T("Профілю цієї копії немає на консолі") : T("Відновити її можна в Kefir Hub"));
    m.opts.push_back({T("Видалити"),"",true,[this,f] {
        confirmDropCopies(T("Видалити копію?"),whenText(f.date)+" · "+spaceLabel(f.size),{f.path});
    }});
    m.focus=0;
    if (m.opts.size()==1) { m.opts.insert(m.opts.begin(),{T("Назад"),"",false,[this]{closeModal();}}); m.pair=true; }
    openModal(std::move(m));
}

void App::confirmDropCopies(const std::string& title,const std::string& sub,std::vector<std::string> paths) {
    Modal m=gameModal(tileOf(copyGame),title);
    m.sub=sub;
    m.pair=true; m.focus=0;
    m.opts={{T("Ні"),"",false,[this]{closeModal();}},
        {T("Видалити"),"",true,[this,paths] {
            closeModal();
            const bool ok=saves::removeCopies(paths);
            sys::log("save copies: deleted %d%s",int(paths.size()),ok ? "" : ", FAILED");
            if (ok) std::erase_if(copies,[&](const auto& f){return std::find(paths.begin(),paths.end(),f.path)!=paths.end();});
            else invalidateCopies();
            if (scanWorker.joinable()) invalidateCopies();    // той перегляд ще бачив видалене
            if (!ok) notify(T("Не вдалося видалити копію"));
            const bool left=std::any_of(copies.begin(),copies.end(),[this](const auto& f){return f.game==copyGame;});
            if (left) buildSettings(); else closeGameCopies();
        }}};
    openModal(std::move(m));
}

} // namespace ui
