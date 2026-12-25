#include "ports.hpp"
#include "app.hpp"
#include "history.hpp"
#include "icons.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ui {
namespace {
SetItem row(std::string name, std::string value, std::function<void(int)> fn = {}) {
    SetItem it{fn ? SAction : SInfo, std::move(name), std::move(value)};
    it.change = std::move(fn);
    return it;
}

SetItem option(const char* name, std::vector<std::string> labels, int current, std::function<void(int)> change) {
    if (current < 0 || current >= int(labels.size())) return row(name, "—");
    auto it = row(name, labels[current]);
    it.kind = SChoice;
    it.cur = current;
    it.opts = std::move(labels);
    it.change = [current, n = int(it.opts.size()), change](int d) { change((current + d + n) % n); };
    return it;
}
}

void App::deviceSettings() {
    // Звертаємося до служб лише на відкритій сторінці.
    auto section = [&](const char* title, int icon, auto fill) {
        SetSection s{ title, "", {}, icon };
        if (si == int(sets.size())) {
            (this->*fill)(s);
            if (s.items.empty()) s.items.push_back(row(T("Недоступно"), ""));
        }
        sets.push_back(std::move(s));
    };
    section(T("Bluetooth-аудіо"), icons::Bluetooth, &App::audioItems);
    sets.back().groupStart = true;
    section(T("Пам’ять"), icons::Storage, &App::storageItems);
    section(T("Акумулятор"), icons::Battery, &App::batteryItems);
    section(T("Резервні копії"), icons::Backup, &App::copiesItems);
    section(T("Дата й час"), icons::Clock, &App::clockItems);
    section(T("Телевізор"), icons::Screen, &App::tvItems);
    section(T("Сповіщення"), icons::History, &App::historyItems);
}

void App::stopAudioScan() {
    if (audioScanning) btmsysStopAudioDeviceDiscovery();
    audioScanning = false;
    if (audioReady) btmsysExit();
    audioReady = false;
}

void App::settingsTick() {
    int page = zone == ZSet && si < int(sets.size()) ? sets[si].icon : -1;
    if (sizeThread.joinable() && sizesDone && !pending) {
        sizeThread.join();
        if (!stopSizes) { sizes = std::move(sizeResult); sizesValid = true; }
        stopSizes = false;
        if (page == icons::Storage) {
            const auto focus = sj < int(sets[si].items.size()) ? sets[si].items[sj].label : std::string();
            buildSettings(); hits.clear();
            const auto& items = sets[si].items;              // порядок змінився — фокус лишається на тій самій грі
            for (int i = 0; i < int(items.size()); ++i) if (items[i].label == focus) { sj = i; break; }
        }
    }
    if (audioScanning && armGetSystemTick() >= audioDeadline) {
        btmsysStopAudioDeviceDiscovery();
        audioScanning = false;
    }
    if ((page == icons::Clock || page == icons::Bluetooth || (page == icons::Battery && time - batteryAt >= 1)) && !pending) {
        auto& section = sets[si];
        const auto focus = section.items[sj].label;
        const auto count = section.items.size();
        section.items.clear(); section.note.clear();
        if (page == icons::Clock) clockItems(section); else if (page == icons::Battery) batteryItems(section); else audioItems(section);
        if (section.items.empty()) section.items.push_back(row(T("Недоступно"), ""));
        for (int i=0; i<int(section.items.size()); ++i) if (section.items[i].label==focus) { sj=i; break; }
        sj = std::clamp(sj,0,int(section.items.size())-1);
        if (count != section.items.size() || section.items[sj].label != focus) hits.clear();
        setKnob.resize(section.items.size());
    }
}

void App::audioItems(SetSection& s) {
    auto& items = s.items;
    bool enabled = sys::bluetoothEnabled();
    auto toggle = row("Bluetooth", "", [this, enabled](int) {
        if (enabled) stopAudioScan();
        sys::setBluetooth(!enabled);
    });
    toggle.kind = SToggle; toggle.on = enabled;
    items.push_back(std::move(toggle));
    if (!enabled) { stopAudioScan(); return; }
    if (!audioReady) audioReady = hosversionAtLeast(13,0,0) && ports::exists("btm:sys") && R_SUCCEEDED(btmsysInitialize());
    if (!audioReady) { items.push_back(row(T("Недоступно"), "")); return; }
    bool connecting = false;
    btmsysIsConnectingAudioDevice(&connecting);
    if (connecting) items.push_back(row(T("Підключення…"), ""));
    else items.push_back(row(audioScanning ? T("Зупинити пошук") : T("Знайти пристрій"), "", [this](int) {
        if (audioScanning) { btmsysStopAudioDeviceDiscovery(); audioScanning = false; return; }
        if (R_FAILED(btmsysStartAudioDeviceDiscovery())) { notify(T("Не вдалося почати пошук")); return; }
        audioDeadline = armGetSystemTick() + armNsToTicks(30000000000ULL);
        audioScanning = true;
    }));
    if (audioScanning) s.note = T("Увімкніть режим сполучення на навушниках.");
    std::vector<BtdrvAddress> seen;
    auto add = [&](auto get, int max, bool connected, bool paired) {
        BtmAudioDevice list[15]{};
        s32 count = 0;
        if (R_FAILED(get(list, max, &count))) return;
        for (int i = 0; i < std::min(count, max); ++i) {
            const auto addr = list[i].addr;
            if (std::any_of(seen.begin(), seen.end(), [&](auto a){ return !memcmp(&addr,&a,sizeof a); })) continue;
            seen.push_back(addr);
            std::string name(list[i].name, strnlen(list[i].name, sizeof list[i].name));
            if (name.empty()) {
                char b[32]; snprintf(b,sizeof b,"Bluetooth %02X%02X",addr.address[4],addr.address[5]); name=b;
            }
            items.push_back(row(name, connected ? T("Підключено") : paired ? T("Збережено") : "", [this,addr,connected,paired,name](int) {
                if (audioScanning) { btmsysStopAudioDeviceDiscovery(); audioScanning = false; }
                Modal m{ellipsize(name,24,Semi,370),"",{}};
                m.opts.push_back({connected ? T("Відключити") : T("Підключити"),"",false,[this,addr,connected] {
                    closeModal();
                    Result rc = connected ? btmsysDisconnectAudioDevice(addr) : btmsysConnectAudioDevice(addr);
                    if (R_FAILED(rc)) notify(T("Не вдалося змінити підключення"));
                    buildSettings();
                }});
                if (paired && !connected) m.opts.push_back({T("Забути пристрій"),"",true,[this,addr] {
                    closeModal();
                    if (R_FAILED(btmsysRemoveAudioDevicePairing(addr))) notify(T("Не вдалося змінити підключення"));
                    buildSettings();
                }});
                openModal(std::move(m));
            }));
        }
    };
    add(btmsysGetConnectedAudioDevices,8,true,true);
    add(btmsysGetPairedAudioDevices,10,false,true);
    if (audioScanning) add(btmsysGetDiscoveredAudioDevice,15,false,false);
}

void App::batteryItems(SetSection& s) {
    batteryAt = time;
    const auto b = sys::battery();
    auto add = [&](const char* name, const char* format, float v) {
        char buf[48]; snprintf(buf, sizeof buf, T(format), v);
        s.items.push_back(row(name, std::isnan(v) ? "—" : buf));
    };
    static const char* const CHARGER[] = { "Не під'єднано", "Звичайна зарядка", "Слабка зарядка", "Несумісна зарядка" };
    add(T("Заряд"), "%.1f%%", b.percent);
    s.items.push_back(row(T("Живлення"), b.charger >= 0 && b.charger < 4 ? T(CHARGER[b.charger]) : "—"));
    if (b.minutes >= 0) s.items.push_back(row(T("До розрядження"), b.minutes >= 60 ? i18n::fmt("%d год %d хв", b.minutes / 60, b.minutes % 60) : i18n::fmt("%d хв", b.minutes)));
    s.items.back().cardEnd = true;
    add(T("Стан акумулятора"), "%.0f%%", b.health);
    add(T("Залишок"), "%.0f мА·год", b.left);
    add(T("Повна місткість"), "%.0f мА·год", b.full);
    add(T("Заводська місткість"), "%.0f мА·год", b.design);
    add(T("Цикли зарядки"), "%.0f", b.cycles);
    s.items.back().cardEnd = true;
    add(T("Струм"), "%+.0f мА", std::round(b.current) + 0.f);   // + 0 — щоб не було «-0»
    s.items.back().sub = T("Плюс — заряджається, мінус — розряджається");
    add(T("Напруга"), "%.2f В", b.voltage);
    add(T("Температура"), "%.1f °C", b.temp);
}

void App::clockItems(SetSection& s) {
    auto fail = [this] { notify(T("Не вдалося змінити час")); };
    u8 automatic = 0;
    Service* clock = timeGetServiceSession();
    if (R_FAILED(serviceDispatchOut(clock, 100, automatic))) return;
    auto sync = row(T("Синхронізація через інтернет"), "", [automatic,fail](int) {
        const u8 next = !automatic;
        if (R_FAILED(serviceDispatchIn(timeGetServiceSession(), 101, next))) fail();
    });
    sync.kind = SToggle; sync.on = automatic;
    s.items.push_back(std::move(sync));
    TimeLocationName location{};
    if (R_SUCCEEDED(timeGetDeviceLocationName(&location))) {
        s.items.push_back(row(T("Часовий пояс"), location.name, [this,location,fail](int) {
            Modal m{T("Часовий пояс"),"",{}};
            s32 total = 0;
            if (R_FAILED(timeGetTotalLocationNameCount(&total))) { fail(); return; }
            for (int i=0; i<total;) {
                TimeLocationName batch[32]{}; s32 n = 0;
                if (R_FAILED(timeLoadLocationNameList(i,batch,32,&n)) || n<=0) { fail(); return; }
                for (int k=0;k<n;++k) {
                    auto loc = batch[k];
                    bool selected = !strcmp(loc.name,location.name);
                    if (selected) m.focus = int(m.opts.size());
                    m.opts.push_back({loc.name,selected ? "•" : "",false,[this,loc,fail] {
                        closeModal();
                        if (R_FAILED(timeSetDeviceLocationName(&loc))) fail();
                        statusTimer = 0; buildSettings();
                    }});
                }
                i+=n;
            }
            if (!m.opts.empty()) openModal(std::move(m));
        }));
    }
    u64 timestamp = 0;
    TimeCalendarTime c{}; TimeCalendarAdditionalInfo info{};
    if (R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock,&timestamp)) ||
        R_FAILED(timeToCalendarTimeWithMyRule(timestamp,&c,&info))) return;
    char buf[32];
    snprintf(buf,sizeof buf,"%04u-%02u-%02u %02u:%02u",c.year,c.month,c.day,c.hour,c.minute);
    auto edit = [this,initial=std::string(buf),fail](int) {
        std::string value=initial;
        if (!sys::keyboard(value,T("РРРР-ММ-ДД ГГ:ХХ")) || value == initial) return;
        int y,m,d,h,min; char extra;
        if (sscanf(value.c_str(),"%4d-%2d-%2d %2d:%2d%c",&y,&m,&d,&h,&min,&extra)!=5 ||
            y<2000 || y>2060 || m<1 || m>12 || d<1 || d>31 || h<0 || h>23 || min<0 || min>59) { fail(); return; }
        TimeCalendarTime desired{u16(y),u8(m),u8(d),u8(h),u8(min),0,0}, check{};
        TimeCalendarAdditionalInfo data{};
        u64 stamps[2]{}; s32 count=0;
        if (R_FAILED(timeToPosixTimeWithMyRule(&desired,stamps,2,&count)) || count!=1 ||
            R_FAILED(timeToCalendarTimeWithMyRule(stamps[0],&check,&data)) ||
            check.year!=y || check.month!=m || check.day!=d || check.hour!=h || check.minute!=min ||
            R_FAILED(timeSetCurrentTime(TimeType_LocalSystemClock,stamps[0]))) fail();
        statusTimer = 0;
    };
    if (automatic) s.items.push_back(row(T("Дата й час"),buf));
    else s.items.push_back(row(T("Дата й час"),buf,edit));
}

void App::tvItems(SetSection& s) {
    SetSysTvSettings tv{};
    auto fail = [this]{ notify(T("Не вдалося змінити налаштування телевізора")); };
    if (R_SUCCEEDED(setsysGetTvSettings(&tv))) {
        auto edit = [fail](auto fn) {                // прочитати свіже, змінити одне поле, записати
            SetSysTvSettings v{};
            if (R_FAILED(setsysGetTvSettings(&v))) { fail(); return; }
            fn(v);
            if (R_FAILED(setsysSetTvSettings(&v))) fail();
        };
        s.items.push_back(option(T("Роздільна здатність"),{T("Авто"),"1080p","720p","480p"},tv.tv_resolution,
            [edit](int i){ edit([i](SetSysTvSettings& v){ v.tv_resolution = i; }); }));
        s.items.push_back(option(T("Діапазон RGB"),{T("Авто"),T("Повний"),T("Обмежений")},tv.rgb_range,
            [edit](int i){ edit([i](SetSysTvSettings& v){ v.rgb_range = i; }); }));
        // Розмір екрана: underscan — на скільки відсоткових пунктів менше за 100% (у стоку 95–100%)
        std::vector<std::string> sizes; for (int p = 100; p >= 95; p--) sizes.push_back(std::to_string(p) + "%");
        auto size = option(T("Розмір екрана"), sizes, std::clamp(int(tv.underscan), 0, 5),
            [edit](int i){ edit([i](SetSysTvSettings& v){ v.underscan = u32(i); }); });
        size.sub = T("Зменште, якщо краї зображення обрізано");
        s.items.push_back(std::move(size));
        // HDMI-CEC (TvFlag біт 2, AllowsCec): телевізор вмикається й перемикає вхід разом із консоллю
        constexpr u32 kCec = 1u << 2;
        SetItem cec{SToggle, T("Узгоджувати живлення з ТВ"), ""};
        cec.on = tv.flags & kCec;
        cec.sub = T("Телевізор вмикається разом із консоллю");
        cec.change = [edit](int){ edit([](SetSysTvSettings& v){ v.flags ^= kCec; }); };
        s.items.push_back(std::move(cec));
    }
    if (R_SUCCEEDED(audctlInitialize())) {
        AudioOutputMode mode{};
        if (R_SUCCEEDED(audctlGetOutputModeSetting(&mode,AudioTarget_Tv))) {
            s.items.push_back(option(T("Звук"),{T("Моно"),T("Стерео"),T("Об’ємний"),T("Авто")},int(mode)-1,
                [fail](int i) {
                    if (R_FAILED(audctlInitialize())) { fail(); return; }
                    if (R_FAILED(audctlSetOutputModeSetting(AudioTarget_Tv,AudioOutputMode(i+1)))) fail();
                    audctlExit();
                }));
        }
        audctlExit();
    }
}

std::string spaceLabel(u64 size) {
    char buf[48];
    if (size && size < (1ULL<<20)) snprintf(buf,sizeof buf,"%llu KB",(unsigned long long)((size+1023)>>10));
    else if (size >= (1ULL<<30)) snprintf(buf,sizeof buf,"%.2f GB",double(size)/(1ULL<<30));
    else snprintf(buf,sizeof buf,"%.1f MB",double(size)/(1ULL<<20));
    return buf;
}

void App::storageItems(SetSection& s) {
    auto space = [&](const char* label, NcmStorageId storage) {
        s64 total=0, available=0;
        std::string value="—";
        if (R_SUCCEEDED(nsGetStorageSize(storage,&total,&available)) && total>0 && available>=0)
            value = spaceLabel(available) + " / " + spaceLabel(total);
        auto it = row(label,value); it.sub=T("Вільно / усього");
        s.items.push_back(std::move(it));
    };
    space(T("Пам'ять консолі"),NcmStorageId_BuiltInUser);
    space(T("SD-карта"),NcmStorageId_SdCard);
    std::vector<u64> ids;
    for (const auto& t: tiles) if (t.g.id!=sys::kAppSlotId) ids.push_back(t.g.id);
    if (!sizeThread.joinable() && !ids.empty() && !sizesValid) {
        sizesDone=false;
        sizeThread=std::thread([this,ids=std::move(ids)] {
            std::vector<SizeEntry> result;
            for (u64 id:ids) {
                if (stopSizes) break;
                NsApplicationOccupiedSize raw{};
                if (R_FAILED(nsCalculateApplicationOccupiedSize(id,&raw))) continue;
                // NS повертає чотири записи по 32 байти, по одному на носій.
                struct Entry { u8 storage, padding[7]; u64 base,patch,dlc; } parts[4];
                static_assert(sizeof parts == sizeof raw);
                memcpy(parts,&raw,sizeof parts);
                SizeEntry e{id,0,0};
                for (const auto& part: parts) {
                    const u64 bytes=part.base+part.patch+part.dlc;
                    if (part.storage==NcmStorageId_BuiltInUser) e.internal+=bytes;
                    if (part.storage==NcmStorageId_SdCard) e.sd+=bytes;
                }
                result.push_back(e);
            }
            sizeResult=std::move(result);
            sizesDone=true;
        });
    }
    struct Line { u64 bytes; const Tile* tile; const SizeEntry* size; };
    std::vector<Line> order;                                  // найбільші зверху: сюди йдуть по вільне місце
    for (const auto& t: tiles) {
        if (t.g.id==sys::kAppSlotId) continue;
        const auto e=std::find_if(sizes.begin(),sizes.end(),[&](const SizeEntry& x){return x.id==t.g.id;});
        const auto* size=e==sizes.end() ? nullptr : &*e;
        order.push_back({size ? size->internal+size->sd : 0,&t,size});
    }
    std::stable_sort(order.begin(),order.end(),[](const Line& a,const Line& b){return a.bytes>b.bytes;});
    for (const auto& [bytes,tile,size]: order) {
        const Tile& t=*tile;
        const u64 id=t.g.id;
        auto it=row(t.g.name, sizesValid ? "—" : "…");
        if (size) {
            it.value=spaceLabel(bytes);
            if (size->internal) it.sub=std::string(T("Пам'ять консолі"))+" "+spaceLabel(size->internal);
            if (size->sd) it.sub+=std::string(size->internal?" · ":"")+T("SD-карта")+" "+spaceLabel(size->sd);
        }
        if (t.g.onCard) it.sub=std::string(T("Картридж"))+(it.sub.empty() ? "" : " · "+it.sub);
        else if (!isKefirForwarder(t.g) && !sys::game::active()) {
            it.kind=SAction;
            it.change=[this,id](int) {
                if (sys::game::active()) return;
                if (const auto* tile = tileOf(id)) {
                    Modal m = gameModal(tile,ellipsize(tile->g.name,24,Semi,365));
                    for (const auto& e:sizes) if (e.id==id) {
                        m.stats.push_back({spaceLabel(e.internal),T("Пам'ять консолі")});
                        m.stats.push_back({spaceLabel(e.sd),T("SD-карта")});
                    }
                    m.opts={{T("Назад"),"",false,[this]{closeModal();}},
                            {T("Видалити гру"),"",true,[this,id]{
                                closeModal();
                                if (const auto* t=tileOf(id)) confirmDeleteTile(*t);
                            }}};
                    openModal(std::move(m));
                }
            };
        }
        s.items.push_back(std::move(it));
    }
}

void App::removeProfile(AccountUid uid,std::string name) {
    if (users.size()<2 || sys::game::active() || !accountUidIsValid(&uid)) { closeModal(); return; }
    Modal m{i18n::fmt("Видалити «%s»?",name.c_str()),T("Ви втратите доступ до збережень цього профілю. Цю дію не можна скасувати."),{}};
    m.pair=true; m.focus=0;
    m.opts={
        {T("Скасувати"),"",false,[this]{closeModal();}},
        {T("Видалити профіль"),"",true,[this,uid,name]{
            closeModal();
            std::string typed;
            if (!sys::keyboard(typed,T("Введіть ім’я профілю для підтвердження"))) return;
            if (typed!=name) { notify(T("Ім’я не збігається")); return; }
            auto current=sys::users();
            bool found=std::any_of(current.begin(),current.end(),[&](const auto& u){return sameUser(u.uid,uid) && u.name==name;});
            if (!found || current.size()<2 || sys::game::active()) { notify(T("Не вдалося видалити профіль")); return; }
            stopCopies();
            if (!sys::deleteProfile(uid)) { notify(T("Не вдалося видалити профіль")); return; }
            modalA=0;
            reloadUsers();
            launchUser=-1; rescanIn=0;
            buildSettings();
            notify(i18n::fmt("«%s» видалено",name.c_str()));
        }}
    };
    openModal(std::move(m));
}

void App::historyItems(SetSection& s) {
    const auto messages=history::read();
    if (messages.empty()) { s.items.push_back(row(T("Сповіщень немає"),"")); return; }
    auto clear=row(T("Очистити історію"),"",[this](int){
        Modal m{T("Очистити історію?"),"",{}};
        m.pair=true; m.focus=0;
        m.opts={{T("Скасувати"),"",false,[this]{closeModal();}},
                {T("Очистити"),"",true,[this]{ closeModal(); if (remove(history::path)) notify(T("Не вдалося очистити історію")); buildSettings(); }}};
        openModal(std::move(m));
    });
    s.items.push_back(std::move(clear));
    for (auto i=messages.rbegin();i!=messages.rend();++i) {
        auto text=i->message, stamp=i->stamp;
        s.items.push_back(row(text,stamp,[this,text,stamp](int){
            Modal m{stamp,text,{{"OK","",false,[this]{closeModal();}}}};
            openModal(std::move(m));
        }));
    }
}
} // namespace ui
