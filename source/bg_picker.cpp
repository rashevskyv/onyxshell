// Вибір фону: живе прев'ю на весь екран і стрічка мініатюр унизу. Перша картка — «З Альбому»:
// тією ж стрічкою показує знімки, вибраний копіюється в sd:/config/onyxshell/backgrounds.
#include "app.hpp"
#include <deque>
#include <mutex>
#include <condition_variable>
#include <sys/stat.h>

namespace ui {
namespace {

constexpr float CW = 208, CH = 117, CGAP = 20, STRIP_Y = 532, VIEW_W = 1280 - 2 * EDGE;
constexpr int TW = 416, TH = 234;            // мініатюри — удвічі більші за картку, щоб і на 1080p були чіткі
constexpr int KEEP = 8;                      // мініатюри довкола фокуса; далекі звільняються

enum Page { PBg = 0, PShot = 1, PFull = 2, PLook = 3 };
using LoadFn = std::function<bool(int&, int&, std::vector<uint8_t>&)>;
struct Job { int gen, page, idx; LoadFn load; };
struct Done { int gen = 0, page = 0, idx = 0, w = 0, h = 0; std::vector<uint8_t> px; bool ok = false; };

// Один фоновий потік декодує файли з SD і знімки Альбому, щоб навігація не смикалась. Термінові запити — першими.
class Loader {
    std::thread th; std::mutex mx; std::condition_variable cv;
    std::deque<Job> q; std::deque<Done> done; bool quit = false;
    void loop() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> lk(mx);
                cv.wait(lk, [this] { return quit || !q.empty(); });
                if (quit) return;
                j = std::move(q.front()); q.pop_front();
            }
            Done d; d.gen = j.gen; d.page = j.page; d.idx = j.idx;
            d.ok = j.load(d.w, d.h, d.px);
            std::lock_guard<std::mutex> lk(mx);
            done.push_back(std::move(d));
        }
    }
public:
    void push(Job j, bool urgent) {
        if (!th.joinable()) th = std::thread([this] { loop(); });
        { std::lock_guard<std::mutex> lk(mx); if (urgent) q.push_front(std::move(j)); else q.push_back(std::move(j)); }
        cv.notify_one();
    }
    void drop(int page) { std::lock_guard<std::mutex> lk(mx); std::erase_if(q, [page](const Job& j) { return j.page == page; }); }
    bool pop(Done& d) {
        std::lock_guard<std::mutex> lk(mx);
        if (done.empty()) return false;
        d = std::move(done.front()); done.pop_front();
        return true;
    }
    void stop() {
        { std::lock_guard<std::mutex> lk(mx); quit = true; q.clear(); }
        cv.notify_all();
        if (th.joinable()) th.join();
        std::lock_guard<std::mutex> lk(mx);
        done.clear(); quit = false;
    }
};
Loader thumbLoader;

std::vector<CapsAlbumEntry> listShots() {
    std::vector<CapsAlbumEntry> all;
    for (CapsAlbumStorage st : { CapsAlbumStorage_Sd, CapsAlbumStorage_Nand }) {
        u64 n = 0;
        if (R_FAILED(capsaGetAlbumFileCount(st, &n)) || !n) continue;
        std::vector<CapsAlbumEntry> v(n);
        u64 got = 0;
        if (R_FAILED(capsaGetAlbumFileList(st, &got, v.data(), n))) continue;
        v.resize(std::min(got, n));
        for (auto& e : v) if (e.file_id.content == CapsAlbumFileContents_ScreenShot) all.push_back(e);
    }
    auto key = [](const CapsAlbumFileDateTime& d) {
        return (u64(d.year) << 40) | (u64(d.month) << 32) | (u64(d.day) << 24) | (u64(d.hour) << 16) | (u64(d.minute) << 8) | d.second;
    };
    std::sort(all.begin(), all.end(), [&](const CapsAlbumEntry& a, const CapsAlbumEntry& b) {
        const u64 ka = key(a.file_id.datetime), kb = key(b.file_id.datetime);
        return ka != kb ? ka > kb : a.file_id.datetime.id > b.file_id.datetime.id;
    });
    return all;
}

// Знімок з Альбому в RGBA: мініатюра 320×180 чи повний 1280×720. Робочий буфер — не менший за JPEG у файлі.
bool shotPixels(const CapsAlbumEntry& e, bool full, int& w, int& h, std::vector<uint8_t>& px) {
    std::vector<uint8_t> work(std::max<u64>(e.size, 0x1000));
    px.resize(full ? 1280 * 720 * 4 : 320 * 180 * 4);
    u64 ww = 0, hh = 0;
    const Result rc = full ? capsaLoadAlbumScreenShotImage(&ww, &hh, &e.file_id, px.data(), px.size(), work.data(), work.size())
                           : capsaLoadAlbumScreenShotThumbnailImage(&ww, &hh, &e.file_id, px.data(), px.size(), work.data(), work.size());
    if (R_FAILED(rc) || !ww || !hh || ww * hh * 4 > px.size()) return false;
    w = int(ww); h = int(hh);
    px.resize(size_t(w) * h * 4);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;      // альфа в знімку не заповнена
    return true;
}

// Фокус тримається щонайменше за одну картку від краю
float follow(float cur, int sel, int n) {
    const float x = sel * (CW + CGAP), total = n * (CW + CGAP) - CGAP, maxS = std::max(0.f, total - VIEW_W);
    return std::clamp(std::clamp(cur, x + 2 * CW + CGAP - VIEW_W, x - CW - CGAP), 0.f, maxS);
}

float stripMax(int n) { return std::max(0.f, n * (CW + CGAP) - CGAP - VIEW_W); }

// Чому файл не можна вибрати — поруч із його назвою
std::string blockedText(const bg::Option& o) {
    const auto& i = o.info;
    if (!i.w) return T("Не вдалося прочитати файл");
    if (i.animated) return i18n::fmt("Завеликий для меню: %d × %d, %d МБ", i.w, i.h, int((i.bytes + (1 << 20) - 1) >> 20));
    return i18n::fmt("Завеликий для меню: %d × %d", i.w, i.h);
}

} // namespace

void App::freeBgThumbs() {
    for (auto& t : bgThumbs) freeImage(t.img);
    for (auto& t : albumThumbs) freeImage(t.img);
    bgThumbs.clear(); albumThumbs.clear();
    freeImage(albumFull); albumFullFor = -1;
}

// ---------- спільний фон і фони вкладок ----------
int App::bgDefault() const {
    for (int i = 0; i < int(bgs.size()); i++) if (bgs[i].id == cfg.background && !bgs[i].blocked) return i;
    return 0;
}

const std::string* App::ownBg(int tab) const {
    if (cfg.tabBgs.empty()) return nullptr;
    const std::string key = tabKey(tab);
    for (const auto& [k, id] : cfg.tabBgs) if (k == key) return &id;
    return nullptr;
}

int App::tabBg(int tab) const {
    if (const std::string* own = ownBg(tab)) for (int i = 0; i < int(bgs.size()); i++) if (bgs[i].id == *own && !bgs[i].blocked) return i;
    return bgDefault();                                      // свого немає, файл видалили з SD або він завеликий
}

void App::setTabBg(int tab, const std::string& id) {
    const std::string key = tabKey(tab);
    std::erase_if(cfg.tabBgs, [&](const auto& e) { return e.first == key; });
    if (!id.empty()) cfg.tabBgs.push_back({ key, id });
    markDirty();
}

void App::refreshBgs() {
    const std::string cur = bgs.empty() ? cfg.background : bgs[bgIndex].id;
    bgs = bg::scan(); bg::dropCache(); bgGen++;
    bgIndex = -1;                                            // показаного файла вже немає — bgSync поставить потрібний
    for (int i = 0; i < int(bgs.size()); i++) if (bgs[i].id == cur) bgIndex = i;
    if (bgIndex < 0) { bgIndex = bgDefault(); bg::apply(bgs[bgIndex]); }
    bgNext.clear();
}

void App::bgSync() {
    if (bgs.empty() || bgOpen) return;                       // у виборі фону на екрані — прев'ю
    const int want = tabBg(libTab);
    if (want == bgIndex && !bgForce) {
        if (!bgNext.empty() && bg::prepared()) { bg::cancelPrepared(); bgNext.clear(); }
        return;
    }
    if (bgNext != bgs[want].id) { if (!bg::prepare(bgs[want])) return; bgNext = bgs[want].id; }
    if (!bg::prepared()) return;                             // файл ще читається — поки що попередній фон
    if (framesOn && zone != ZLock && setA < .5f && !bgForce) {   // попередній — одним кадром, далі він тане
        const int k = pw.docked ? 3 : 2;
        const Image was = bg::snapshot(640 * k, 360 * k, ground(), accent(), INK, [this] {
            drawBgDim();
            if (bgOld) imageCover(bgOld, bgOldA);
        });
        freeImage(bgOld);
        bgOld = was; bgOldA = 1;
    }
    bgIndex = want; bgForce = false;
    bg::applyPrepared();
    bgNext.clear();
}

void App::drawBgFade(float dt) {
    if (!bgOld) return;
    bgOldA -= std::min(dt, 1 / 30.f) / .32f;
    if (bgOldA <= 0) { bgOldA = 0; freeImage(bgOld); return; }
    imageCover(bgOld, bgOldA);
}

void App::stopBgLoader() { thumbLoader.stop(); lookThumbFor.clear(); }

void App::lookThumbPoll() {
    if (bgOpen || bgs.empty() || zone != ZModal || !modal.lookSheet) return;
    const bg::Option& o = bgs[tabBg(libTab)];
    if (lookThumbFor != o.id) {
        lookThumbFor = o.id; lookThumbGen++;
        freeImage(lookThumb);
        if (o.isFile()) thumbLoader.push({ bgGen, PLook, lookThumbGen, [o](int& w, int& h, std::vector<uint8_t>& px) { return bg::filePixels(o, 160, 90, w, h, px); } }, true);
        else lookThumb = bg::builtinThumb(o, 160, 90, accent(), INK);
    }
    Done d;
    while (thumbLoader.pop(d)) if (d.ok && d.page == PLook && d.idx == lookThumbGen) { freeImage(lookThumb); lookThumb = imageRGBA(d.w, d.h, d.px.data(), false); }
}

void App::openBgPicker(int tab) {
    if (bgs.empty()) return;
    bgPickTab = tab; bgNext.clear();
    if (const int cur = tab < 0 ? bgDefault() : tabBg(tab); cur != bgIndex) { bgIndex = cur; bg::apply(bgs[cur]); }   // у відкритої вкладки міг бути свій
    bgOpen = true; bgBack = false; bgAlbum = false; bgInfo = bgFree = false; bgInfoA = 0;
    bgWas = bgIndex; bgSel = bgIndex + 1; bgApplyAt = -1; bgDip = 0; bgPageA = 0;
    freeBgThumbs();
    bgThumbs.assign(bgs.size() + 1, {});
    bgBuiltins = true; bgGen++;
    bgScroll = follow(0, bgSel, int(bgThumbs.size()));
    zone = ZBg;
}

void App::closeBgPicker(bool keep) {
    stopBgLoader();
    if (keep) {
        if (bgSel > 0 && bgSel - 1 != bgIndex) { bgIndex = bgSel - 1; bg::apply(bgs[bgIndex]); }
        if (bgPickTab < 0) applyBg(bgIndex);
        else if (bgIndex != bgWas || ownBg(bgPickTab)) setTabBg(bgPickTab, bgs[bgIndex].id);   // той самий, що й був, — лишається «як усюди»
    }                                                        // скасовано — фон вкладки поверне bgSync
    freeBgThumbs();
    albumShots.clear();
    bgOpen = bgAlbum = bgInfo = false; bgApplyAt = albumFullAt = -1;
}

void App::rescanBgs(const std::string& previewId, const std::string& savedId) {
    thumbLoader.drop(PBg);
    for (auto& t : bgThumbs) freeImage(t.img);
    bgs = bg::scan(); bg::dropCache(); bgGen++;
    bgIndex = bgWas = 0;
    for (int i = 0; i < int(bgs.size()); i++) { if (bgs[i].id == previewId) bgIndex = i; if (bgs[i].id == savedId) bgWas = i; }
    bgThumbs.assign(bgs.size() + 1, {});
    bgBuiltins = true;
    bgSel = std::clamp(bgSel, 0, int(bgs.size()));
}

void App::bgFocus(int i) {
    bgFree = false;
    bgSel = i; bgApplyAt = -1; bgInfo = false;
    if (i == 0 || i - 1 == bgIndex) return;                  // «З Альбому» — прев'ю лишається
    const bg::Option& o = bgs[i - 1];
    if (o.blocked) return;                                   // завеликий: прев'ю лишається, підпис скаже чому
    if (o.isFile()) bgApplyAt = nowSec() + .22f;              // файл з SD — коли фокус зупиниться; доти мініатюра на весь екран
    else { bgIndex = i - 1; bg::apply(o); bgDip = 1; }
}

void App::openAlbumPage() {
    albumShots = listShots();
    albumThumbs.assign(albumShots.size(), {});
    albumSel = 0; albumScroll = 0;
    freeImage(albumFull); albumFullFor = -1; albumFullAt = nowSec();
    bgAlbum = true; bgPageA = 0; bgInfo = bgFree = false; bgApplyAt = -1;
}

void App::closeAlbumPage() {
    thumbLoader.drop(PShot); thumbLoader.drop(PFull);
    for (auto& t : albumThumbs) freeImage(t.img);
    albumThumbs.clear(); albumShots.clear();
    freeImage(albumFull); albumFullFor = -1; albumFullAt = -1;
    bgAlbum = bgFree = false; bgPageA = 0;
}

// назад, звідки відкрили (налаштування чи вигляд вкладки): keep — зберегти вибраний фон
void App::leaveBgPicker(bool keep) {
    closeBgPicker(keep);
    if (bgPickTab >= 0) {                                    // відкрили з вигляду вкладки — туди й назад, на той самий рядок
        beforeModal = ZLib; zone = ZModal; bgA = 0;
        tabLookMenu(); lookRow = LookBg;
        return;
    }
    bgBack = true; zone = ZSet;
    buildSettings();
}

void App::importShot(int i) {
    if (i < 0 || i >= int(albumShots.size())) return;
    const CapsAlbumEntry e = albumShots[i];
    mkdir(bg::kDir, 0777);
    const std::string name = bg::albumFileName(e.file_id.datetime), path = std::string(bg::kDir) + "/" + name;
    if (access(path.c_str(), F_OK) != 0) {                   // той самий знімок уже імпортовано — просто вибрати
        std::vector<uint8_t> buf(e.size);
        u64 got = 0;
        if (e.size == 0 || R_FAILED(capsaLoadAlbumFile(&e.file_id, &got, buf.data(), buf.size())) || !got) {
            snd::play(snd::Error); notify(T("Не вдалося взяти знімок з Альбому")); return;
        }
        const std::string tmp = path + ".tmp";
        FILE* f = fopen(tmp.c_str(), "wb");
        const bool ok = f && fwrite(buf.data(), 1, size_t(got), f) == size_t(got);
        if (f) fclose(f);
        if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
            remove(tmp.c_str());
            snd::play(snd::Error); notify(T("Не вдалося записати фон на SD-карту")); return;
        }
    }
    closeAlbumPage();
    const std::string id = "file:" + name;
    rescanBgs(id, bgs[bgWas].id);
    for (int k = 0; k < int(bgs.size()); k++) if (bgs[k].id == id) { bgSel = k + 1; bgIndex = k; bg::apply(bgs[k]); bgDip = 1; }
}

void App::deleteBg(int i) {
    if (i < 0 || i >= int(bgs.size()) || !bgs[i].isFile()) return;
    const bg::Option o = bgs[i];
    Modal m{ T("Видалити фон?"), o.name, {} };
    m.badge = MITrash; m.pair = true;
    m.opts = {
        { T("Ні"), "", false, [this] { closeModal(); } },
        { T("Видалити"), "", true, [this, o] {
            closeModal();
            std::string preview = bgs[bgIndex].id, saved = bgs[bgWas].id;
            const bool wasPreview = preview == o.id, wasSaved = saved == o.id;
            if (wasSaved) saved = cfg.background == o.id ? bgs[0].id : cfg.background;
            if (wasPreview) { preview = saved; for (auto& b : bgs) if (b.id == saved) bg::apply(b); }   // не тримати відкритим файл, що видаляється
            if (remove(o.path.c_str()) != 0) { snd::play(snd::Error); notify(T("Не вдалося видалити файл")); rescanBgs(preview, saved); return; }
            if (cfg.background == o.id) { cfg.background = bgs[0].id; markDirty(); }
            if (std::erase_if(cfg.tabBgs, [&](const auto& e) { return e.second == o.id; })) markDirty();   // вкладки з цим фоном — знову «як усюди»
            rescanBgs(preview, saved);
            if (wasPreview) bgDip = 1;
            bgApplyAt = -1;
            snd::play(snd::Decide);
        } } };
    openModal(std::move(m));
}

bool App::bgSwipeStart(float y) {
    if (zone != ZBg || pending || y < STRIP_Y - 16 || y > STRIP_Y + CH + 16) return false;
    bgDragFrom = bgAlbum ? albumScroll : bgScroll;
    if (bgFree) bgFreeTo = bgDragFrom;                        // дотик зупиняє стрічку, що ще котиться
    return true;
}

void App::bgSwipeMove(float dx) {
    const float lim = stripMax(bgAlbum ? int(albumShots.size()) : int(bgThumbs.size()));
    float s = bgDragFrom - dx;
    if (s < 0) s *= .35f; else if (s > lim) s = lim + (s - lim) * .35f;   // за краєм тягнеться туго й потім повертається
    (bgAlbum ? albumScroll : bgScroll) = bgFreeTo = s;
    bgFree = true; bgInfo = false;
}

void App::bgSwipeEnd(float velocity) {
    const float lim = stripMax(bgAlbum ? int(albumShots.size()) : int(bgThumbs.size()));
    const float glide = std::fabs(velocity) > 300 ? velocity * .45f : 0;   // інерція — як у ряду ігор
    if (glide != 0) flingT = .9f;
    bgFreeTo = std::clamp(bgFreeTo - glide, 0.f, lim);
}

void App::bgPickerPress(u64 k) {
    if (k & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_A | HidNpadButton_X)) bgFree = false;   // кнопками — знову до вибраної картки
    if (k & HidNpadButton_Y) {
        if (!bgAlbum) { bgInfo = !bgInfo; snd::play(bgInfo ? snd::DialogOpen : snd::Back); }
        return;
    }
    if (bgInfo && (k & HidNpadButton_B)) { bgInfo = false; snd::play(snd::Back); return; }
    if (k & HidNpadButton_B) {
        snd::play(snd::Back);
        if (bgAlbum) closeAlbumPage();                        // зі знімків — назад до фонів, нічого не змінюючи
        else leaveBgPicker(false);
        return;
    }
    const int n = bgAlbum ? int(albumShots.size()) : int(bgThumbs.size());
    int sel = bgAlbum ? albumSel : bgSel;
    const int prev = sel;
    if (k & HidNpadButton_AnyLeft) { if (sel <= 0) snd::play(snd::Limit); else sel--; }
    if (k & HidNpadButton_AnyRight) { if (sel >= n - 1) snd::play(snd::Limit); else sel++; }
    if (sel != prev) {
        if (bgAlbum) { albumSel = sel; albumFullAt = nowSec() + .2f; }
        else bgFocus(sel);
    }
    if ((k & HidNpadButton_X) && !bgAlbum && bgSel > 0 && bgs[bgSel - 1].isFile()) { deleteBg(bgSel - 1); return; }
    if (!(k & HidNpadButton_A)) return;
    if (bgAlbum) {
        if (!n) return;
        pressFx("bg" + std::to_string(albumSel));
        later([this] { importShot(albumSel); }, .12f);
    } else if (bgSel == 0) {
        pressFx("bg0");
        later([this] { openAlbumPage(); }, .12f);
    } else if (bgs[bgSel - 1].blocked) snd::play(snd::Error);
    else {
        pressFx("bg" + std::to_string(bgSel));
        later([this] { leaveBgPicker(true); }, .14f);
    }
}

// Перед кадром (не всередині): вбудовані фони малюються в маленькі текстури
void App::bgPrepare() {
    if (!bgOpen || !bgBuiltins) return;
    bgBuiltins = false;
    for (int i = 1; i < int(bgThumbs.size()); i++)
        if (!bgThumbs[i].img && !bgs[i - 1].isFile()) bgThumbs[i].img = bg::builtinThumb(bgs[i - 1], TW, TH, accent(), INK);
}

void App::bgPoll() {
    Done d;
    while (thumbLoader.pop(d)) {
        if (d.gen != bgGen || !d.ok) continue;
        if (d.page == PBg && d.idx < int(bgThumbs.size()) && !bgThumbs[d.idx].img) bgThumbs[d.idx].img = imageRGBA(d.w, d.h, d.px.data(), false);
        else if (d.page == PShot && bgAlbum && d.idx < int(albumThumbs.size()) && !albumThumbs[d.idx].img) albumThumbs[d.idx].img = imageRGBA(d.w, d.h, d.px.data(), false);
        else if (d.page == PFull && bgAlbum && d.idx == albumSel) { freeImage(albumFull); albumFull = imageRGBA(d.w, d.h, d.px.data(), false); albumFullFor = d.idx; }
    }
    const float now = nowSec();
    if (bgApplyAt > 0 && now >= bgApplyAt) {
        bgApplyAt = -1;
        if (bgSel > 0 && bgSel - 1 != bgIndex) { bgIndex = bgSel - 1; bg::apply(bgs[bgIndex]); }
    }
    // мініатюри з диска довкола фокуса — у чергу, далекі — звільнити (вбудовані малює bgPrepare, їх не чіпаємо)
    auto keep = [&](std::vector<Thumb>& th, int sel, int page, auto loadable, auto make) {
        for (int i = 0; i < int(th.size()); i++) {
            if (!loadable(i)) continue;
            const int dist = std::abs(i - sel);               // sel — середина видимого, коли стрічку тягнуть пальцем
            if (dist > KEEP + 4) { if (th[i].img) freeImage(th[i].img); th[i].asked = false; }
            else if (dist <= KEEP && !th[i].asked && !th[i].img) {
                th[i].asked = true;
                thumbLoader.push({ bgGen, page, i, make(i) }, dist == 0);
            }
        }
    };
    auto center = [&](int sel, float scroll, int n) {
        return bgFree ? std::clamp(int((scroll + VIEW_W / 2) / (CW + CGAP)), 0, std::max(0, n - 1)) : sel;
    };
    if (!bgAlbum) {
        keep(bgThumbs, center(bgSel, bgScroll, int(bgThumbs.size())), PBg, [this](int i) { return i > 0 && bgs[i - 1].isFile() && !bgs[i - 1].blocked; }, [this](int i) -> LoadFn {
            return [o = bgs[i - 1]](int& w, int& h, std::vector<uint8_t>& px) { return bg::filePixels(o, TW, TH, w, h, px); };
        });
    } else {
        keep(albumThumbs, center(albumSel, albumScroll, int(albumThumbs.size())), PShot, [](int) { return true; }, [this](int i) -> LoadFn {
            return [e = albumShots[i]](int& w, int& h, std::vector<uint8_t>& px) { return shotPixels(e, false, w, h, px); };
        });
        if (albumFullAt > 0 && now >= albumFullAt && albumSel < int(albumShots.size()) && albumFullFor != albumSel) {
            albumFullAt = -1;
            thumbLoader.drop(PFull);
            thumbLoader.push({ bgGen, PFull, albumSel, [e = albumShots[albumSel]](int& w, int& h, std::vector<uint8_t>& px) { return shotPixels(e, true, w, h, px); } }, true);
        }
    }
}

// Увесь кадр, поки відкритий вибір (і поки налаштування проявляються після нього). false — це не наш кадр.
bool App::drawBgScreen(float dt) {
    const bool bgZone = zone == ZBg || (zone == ZModal && beforeModal == ZBg);
    if (bgOpen && !bgZone) closeBgPicker(false);              // вибір перервано (HOME тощо) — прев'ю не лишається
    if (!bgZone && !(bgBack && zone == ZSet)) return false;
    if (bgOpen) bgPoll();
    const Image* shot = nullptr;                              // знімок з Альбому: повний, а доки вантажиться — мініатюра
    if (bgOpen && bgAlbum && albumSel < int(albumThumbs.size()))
        shot = albumFull && albumFullFor == albumSel ? &albumFull : albumThumbs[albumSel].img ? &albumThumbs[albumSel].img : nullptr;
    const Image* waiting = bgOpen && !bgAlbum && bgApplyAt > 0 && bgSel > 0 && bgThumbs[bgSel].img ? &bgThumbs[bgSel].img : nullptr;
    if (shot) { fillRect(0, 0, 1280, 720, rgb(0x000000)); imageCover(*shot); }
    else {
        bg::draw(time, ground(), accent(), INK, false);
        if (waiting) imageCover(*waiting);                    // свій файл ще вантажиться — доти його мініатюра
    }
    if (shot || waiting || bg::dimmable()) fillRect(0, 0, 1280, 720, withA(shot ? rgb(0x000000) : ground(), cfg.dim / 100.f));
    bgDip = approach(bgDip, 0.f, dt, 9);
    if (bgDip > .01f) fillRect(0, 0, 1280, 720, rgb(0x000000, Uint8(115 * bgDip)));
    const size_t h0 = hits.size();
    drawSettings(dt);                                         // налаштування тануть / проявляються поверх прев'ю
    if (zone != ZSet) hits.resize(h0);
    drawBgPicker(dt);
    if (bgBack && (zone != ZSet || setA > .99f)) bgBack = false;
    drawHints();
    modalA = approach(modalA, zone == ZModal ? 1.f : 0.f, dt, 20);
    drawModal(dt);
    char sig[64]; snprintf(sig, sizeof sig, "b%d:%d:%d:%d:%d", int(zone), int(bgAlbum), bgSel, albumSel, mi);
    if (lastFocusSig != sig) {
        if (!lastFocusSig.empty()) { if (cfg.haptics) sys::vibrateTick(); if (zone == lastZone) snd::play(snd::Focus); }
        lastFocusSig = sig; lastZone = zone;
    }
    return true;
}

void App::drawBgPicker(float dt) {
    const bool on = zone == ZBg || (zone == ZModal && beforeModal == ZBg);
    bgA = approach(bgA, on && bgOpen ? 1.f : 0.f, dt, 16);
    if (bgA < .01f) return;
    bgInfoA = approach(bgInfoA, bgInfo && on ? 1.f : 0.f, dt, 18);
    bgPageA = approach(bgPageA, 1.f, dt, 13);
    const float a = bgA;
    nvgGlobalAlpha(vg, a);
    hits.push_back({ { 0, 0, 1280, 720 }, HBlock, 0, 0 });

    // затінення згори й знизу — підписи читаються на будь-якому фоні
    auto shade = [&](float y0, float y1, float a0, float a1) {
        nvgBeginPath(vg); nvgRect(vg, 0, y0, 1280, y1 - y0);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, y0, 0, y1, nvgRGBA(0, 0, 0, Uint8(255 * a0)), nvgRGBA(0, 0, 0, Uint8(255 * a1))));
        nvgFill(vg);
    };
    shade(0, 150, .5f, 0);
    shade(380, 720, 0, .82f);

    const std::string title = bgAlbum ? std::string(T("Альбом")) : bgPickTab < 0 ? std::string(T("Фон")) : T("Фон") + std::string(" · ") + tabName(bgPickTab);
    text(title, 24, Semi, EDGE, 46, INK, Left, 900);
    if (!bgAlbum) {                                           // ⓘ — де лежать свої фони
        const float cx = 1280 - EDGE - 20, cy = 60;
        fillCircle(cx, cy, 20, withA(rgb(C_ROW), .55f + .4f * bgInfoA));
        mIcon(MIInfo, cx, cy, INK);
        hits.push_back({ { cx - 28, cy - 28, 56, 56 }, HBgInfo, 0, 0 });
    }

    const int n = bgAlbum ? int(albumShots.size()) : int(bgThumbs.size());
    const int sel = bgAlbum ? albumSel : bgSel;
    float& sc = bgAlbum ? albumScroll : bgScroll;
    if (drag == DBgStrip && dragMoved) {}                     // стрічка під пальцем (bgSwipeMove)
    else if (bgFree) {
        flingT = std::max(0.f, flingT - dt);
        sc = approach(sc, bgFreeTo, dt, flingT > 0 ? 5.f : 12.f);
    } else sc = approach(sc, follow(sc, sel, n), dt, 12);
    const int tick = int(std::floor((sc + CW / 2) / (CW + CGAP)));
    if (tick != bgTick) { if (bgFree) snd::play(snd::Scroll); bgTick = tick; }
    const float pa = bgPageA, slide = (1 - pa) * 22;
    nvgGlobalAlpha(vg, a * pa);

    // підпис вибраної картки над стрічкою
    const float ly = STRIP_Y - 34 + slide;
    if (bgAlbum && n) {
        const auto& e = albumShots[sel].file_id;
        char date[40];
        snprintf(date, sizeof date, "%02u.%02u.%04u · %02u:%02u", e.datetime.day, e.datetime.month, e.datetime.year, e.datetime.hour, e.datetime.minute);
        std::string game;
        for (auto& t : tiles) if (t.g.id == e.application_id) { game = t.g.name; break; }
        if (!game.empty()) {
            textMid(game, 22, Medium, EDGE, ly, INK, Left, 760);
            textMid(date, 17, Regular, EDGE + std::min(textWidth(game, 22, Medium), 760) + 16, ly + 1, INK2);
        } else textMid(date, 22, Medium, EDGE, ly, INK);
    } else if (!bgAlbum && sel > 0) {
        const bg::Option& o = bgs[sel - 1];
        textMid(T(o.name.c_str()), 22, Medium, EDGE, ly, INK, Left, o.blocked ? 620 : 900);
        if (o.blocked) textMid(blockedText(o), 17, Regular, EDGE + std::min(textWidth(T(o.name.c_str()), 22, Medium), 620) + 16, ly + 1, INK2);
    }
    if (bgAlbum && !n) textMid(T("В Альбомі немає знімків"), 20, Medium, 640, STRIP_Y + CH / 2, INK2, Center);

    const Color DARK = rgb(C_INK_DARK);
    float ringX = 0;
    for (int i = 0; i < n; i++) {
        const float x = EDGE + i * (CW + CGAP) - sc, y = STRIP_Y + slide;
        if (x + CW < -40 || x > 1320) continue;
        const float ps = pressScale("bg", i);
        nvgSave(vg);
        if (ps != 1.f) { nvgTranslate(vg, x + CW / 2, y + CH / 2); nvgScale(vg, ps, ps); nvgTranslate(vg, -(x + CW / 2), -(y + CH / 2)); }
        if (!bgAlbum && i == 0) {                             // «З Альбому»
            fillRound(x, y, CW, CH, R_S, withA(rgb(C_ROW), .92f));
            icon(icons::Album, x + CW / 2, y + CH / 2 - 12, 30, INK);
            textMid(T("З Альбому"), 15, Medium, x + CW / 2, y + CH / 2 + 25, INK2, Center);
        } else {
            const Image& img = bgAlbum ? albumThumbs[i].img : bgThumbs[i].img;
            if (img) imageFill(img, x, y, CW, CH, R_S);
            else fillRound(x, y, CW, CH, R_S, withA(rgb(C_ROW), .92f));
            strokeRound(x, y, CW, CH, R_S, 1, withA(INK, .14f));
            if (!bgAlbum && bgs[i - 1].blocked) textMid(T(bgs[i - 1].info.w ? "Завеликий" : "Пошкоджений"), 15, Medium, x + CW / 2, y + CH / 2, INK3, Center);
            if (!bgAlbum && i - 1 == bgWas) {                 // поточний фон
                const float bx = x + CW - 18, by = y + 18;
                fillCircle(bx, by, 11, INK);
                const float ck[] = { bx - 5, by + .5f, bx - 1.5f, by + 4, bx + 5, by - 3.5f };
                polyline(ck, 3, 2.2f, DARK);
            }
        }
        if (i != sel) fillRound(x, y, CW, CH, R_S, rgb(0x000000, 70));   // невибрані трохи притушені
        nvgRestore(vg);
        if (i == sel) ringX = x;
        hits.push_back({ { x, y, CW, CH }, HBgCard, i, 0 });
    }
    if (n) gameRing(ringX, STRIP_Y + slide, CW, CH, R_S, a * pa, (bgAlbum ? 1 << 20 : 0) + sel, dt);

    if (bgInfoA > .01f) {                                     // коротко, як картка-підказка під ⓘ
        const float bw = 470, bh = 112, bx = 1280 - EDGE - bw, by = 96 - (1 - bgInfoA) * 8;
        nvgGlobalAlpha(vg, a * bgInfoA);
        fillRound(bx, by, bw, bh, R_M, withA(rgb(C_DIALOG), .97f));
        text(T("Свої фони"), 17, Semi, bx + 24, by + 20, INK);
        text("sd:/config/onyxshell/backgrounds", 15, Regular, bx + 24, by + 50, INK2);
        text(T("Анімований WebP оживає прямо на головній"), 15, Regular, bx + 24, by + 76, INK3, Left, int(bw - 48));
    }
    nvgGlobalAlpha(vg, 1.f);
}

} // namespace ui
