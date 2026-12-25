#include "update.hpp"
#include "net.hpp"
#include "notes.hpp"
#include "sys.hpp"
#include "version.hpp"
#include <switch.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <string>

// Оновлення: раз на добу, коли є інтернет, питаємо GitHub про останній реліз onyxshell. Знайшли новішу версію — у фоні
// завантажуємо її файли в config/onyxshell/update/ і звіряємо з контрольними сумами з GitHub. Нічого на місця не ставимо,
// доки користувач не натисне «Встановити»: тоді файли переходять на свої місця, і консоль перезавантажується.
// HTTPS — системною службою ssl: (сертифікати консолі), без власних TLS-бібліотек.
namespace update {
namespace {
constexpr auto stateFile = "sdmc:/config/onyxshell/update.txt";   // "<час останньої перевірки> <остання версія>"
constexpr auto dir = "sdmc:/config/onyxshell/update";
constexpr auto readyFile = "sdmc:/config/onyxshell/update/version.txt";   // є лише тоді, коли всі файли вже завантажені й звірені
constexpr auto newsFile = "sdmc:/config/onyxshell/news.txt";      // новинки останнього релізу: "=<версія>", далі "<мова> <рядок>"; лишаються й після встановлення
constexpr auto apiHost = "api.github.com";
// Спершу релізи нашого форку; якщо в ньому релізів ще нема (404) — релізи автора.
constexpr const char* apiPaths[] = { "/repos/rashevskyv/onyxshell/releases/latest", "/repos/dmhol/onyxshell/releases/latest" };
constexpr long kDay = 24 * 60 * 60;
constexpr u64 kRetry = 60 * 60;                                   // невдалу автоматичну спробу повторюємо не частіше ніж раз на годину, с

// Файли релізу й куди вони стають. Ті, де need == false, ставимо, лише якщо на картці вже є свій (наприклад, хтось лишив
// стандартний оверлей або onyxloader запускається без файлу в contents).
struct Part { const char* asset; const char* dest; bool need; };
constexpr Part kParts[] = {
    { "onyxshell.nro", "sdmc:/config/onyxshell/onyxshell.nro.new", true },        // відкрите меню не замінити: ядро поставить на старті
    { "onyxcore.nsp", "sdmc:/atmosphere/contents/0100000000001000/exefs.nsp", true },
    { "onyxoverlay.nsp", "sdmc:/atmosphere/contents/010000000000100C/exefs.nsp", false },
    { "onyxloader.nsp", "sdmc:/atmosphere/contents/0100000000001009/exefs.nsp", false },
    { "onyxloader.nsp", "sdmc:/config/onyxshell/onyxloader.nsp", true },
    { "onyxshell-switcher.nro", "sdmc:/switch/onyxshell/onyxshell.nro", false },
};
constexpr const char* kAssets[] = { "onyxshell.nro", "onyxcore.nsp", "onyxoverlay.nsp", "onyxloader.nsp", "onyxshell-switcher.nro" };

Mutex mx;
std::string latest;                 // найновіша відома версія з GitHub (порожньо — не знаємо)
std::string ready;                  // версія, файли якої вже лежать у update/
Thread worker;
bool live = false;                  // потік створено (треба дочекатись і закрити)
std::atomic<bool> quit{ false };
std::atomic<bool> hurry{ false };   // попросили перевірити зараз, а автоматична перевірка ще чекає на інтернет
std::atomic<int> state{ Idle };
std::atomic<long long> got{ 0 }, total{ 0 };

// "1.0.207" або "v1.0.207" → порівняння по числах
int compare(const std::string& a, const std::string& b) {
    unsigned x[3] = {}, y[3] = {};
    sscanf(a.c_str() + (!a.empty() && a[0] == 'v'), "%u.%u.%u", &x[0], &x[1], &x[2]);
    sscanf(b.c_str() + (!b.empty() && b[0] == 'v'), "%u.%u.%u", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

std::atomic<long> checkedAt{ 0 };   // коли востаннє дістали відповідь GitHub
u64 triedAt = 0;                    // тік останньої спроби

void save(long when, const std::string& tag) {
    checkedAt = when;
    if (FILE* f = fopen(stateFile, "w")) { fprintf(f, "%ld %s\n", when, tag.c_str()); fclose(f); }
}

void saveNews(const std::string& body, const std::string& tag) {
    FILE* f = fopen(newsFile, "w");
    if (!f) return;                                       // без новинок усе працює — просто без списку
    fprintf(f, "=%s\n", tag.c_str());
    for (const auto& n : notes::parse(notes::body(body))) fprintf(f, "%s %s\n", n.lang.c_str(), n.text.c_str());
    fclose(f);
}

void clearDir() {
    for (const char* a : kAssets) { remove((std::string(dir) + "/" + a).c_str()); remove((std::string(dir) + "/" + a + ".part").c_str()); }
    remove(readyFile);
    rmdir(dir);
}

// ---------- HTTPS ----------
struct Tls {
    int fd = -1;
    SslContext ctx{}; SslConnection conn{};
    bool hasCtx = false, hasConn = false;
    bool open(const std::string& host) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), "443", &hints, &res) != 0 || !res) return false;
        fd = socket(AF_INET, SOCK_STREAM, 0);
        const bool connected = fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) == 0;
        freeaddrinfo(res);
        if (!connected) return false;
        if (R_FAILED(sslCreateContext(&ctx, SslVersion_Auto))) return false;
        hasCtx = true;
        if (R_FAILED(sslContextCreateConnection(&ctx, &conn))) return false;
        hasConn = true;
        const int out = socketSslConnectionSetSocketDescriptor(&conn, fd);   // сокет тепер у служби ssl
        if (out < 0 && errno != ENOENT) return false;
        fd = out;
        u32 n = 0, certs = 0;
        return R_SUCCEEDED(sslConnectionSetHostName(&conn, host.c_str(), host.size() + 1))
            && R_SUCCEEDED(sslConnectionDoHandshake(&conn, &n, &certs, nullptr, 0));
    }
    bool write(const std::string& s) { u32 n = 0; return R_SUCCEEDED(sslConnectionWrite(&conn, s.data(), s.size(), &n)); }
    int read(char* buf, size_t cap) { u32 n = 0; return R_SUCCEEDED(sslConnectionRead(&conn, buf, cap, &n)) ? int(n) : -1; }
    ~Tls() {
        if (fd >= 0) close(fd);
        if (hasConn) sslConnectionClose(&conn);
        if (hasCtx) sslContextClose(&ctx);
    }
};

std::string header(const std::string& head, const char* name) {   // name — малими літерами, з двокрапкою
    std::string low = head;
    for (char& c : low) c = char(tolower((unsigned char)c));
    const auto k = low.find(std::string("\r\n") + name);
    if (k == std::string::npos) return "";
    auto b = k + 2 + strlen(name);
    while (b < head.size() && head[b] == ' ') b++;
    return head.substr(b, head.find("\r\n", b) - b);
}

// GET з переходами за посиланнями (завантаження з GitHub веде на інший сервер). Тіло — частинами в sink; false від sink
// обриває завантаження. Повертає код HTTP останньої відповіді (0 — не вдалося з'єднатися).
int get(std::string url, const char* accept, const std::function<bool(const char*, size_t)>& sink, long long* length = nullptr) {
    for (int hop = 0; hop < 5 && !quit; hop++) {
        if (url.rfind("https://", 0) != 0) return 0;
        const auto slash = url.find('/', 8);
        const std::string host = url.substr(8, slash - 8), path = slash == std::string::npos ? "/" : url.substr(slash);
        Tls t;
        if (!t.open(host)) { sys::log("update: no connection to %s", host.c_str()); return 0; }
        if (!t.write("GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: onyxshell/" NXS_VERSION "\r\nAccept: " + accept + "\r\nConnection: close\r\n\r\n")) return 0;
        std::string raw;
        char buf[16384];
        size_t sep = std::string::npos;
        while ((sep = raw.find("\r\n\r\n")) == std::string::npos && raw.size() < 32768) {
            const int n = t.read(buf, sizeof buf);
            if (n <= 0) return 0;
            raw.append(buf, n);
        }
        if (sep == std::string::npos) return 0;
        const std::string head = raw.substr(0, sep + 2);
        int status = 0;
        sscanf(head.c_str(), "HTTP/1.%*d %d", &status);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            url = header(head, "location:");
            continue;
        }
        if (status != 200) return status;
        const std::string len = header(head, "content-length:");
        const long long want = len.empty() ? -1 : atoll(len.c_str());
        if (length) *length = want;
        const bool chunked = header(head, "transfer-encoding:").find("chunked") != std::string::npos;
        std::string pend = raw.substr(sep + 4);
        long long seen = 0, left = 0;
        int st = 0;                                            // частини: 0 — рядок розміру, 1 — дані, 2 — CRLF після них
        bool done = false;
        auto feed = [&]() -> bool {
            if (!chunked) { if (!pend.empty() && !sink(pend.data(), pend.size())) return false; seen += pend.size(); pend.clear(); done = want >= 0 && seen >= want; return true; }
            size_t at = 0;
            for (;;) {
                if (st == 0) {
                    const auto e = pend.find("\r\n", at);
                    if (e == std::string::npos) break;
                    left = strtoll(pend.c_str() + at, nullptr, 16); at = e + 2;
                    if (left == 0) { done = true; break; }
                    st = 1;
                } else if (st == 1) {
                    const size_t k = size_t(std::min<long long>(left, pend.size() - at));
                    if (!k) break;
                    if (!sink(pend.data() + at, k)) return false;
                    at += k; left -= k; seen += k;
                    if (!left) st = 2;
                } else {
                    if (pend.size() - at < 2) break;
                    at += 2; st = 0;
                }
            }
            pend.erase(0, at);
            return true;
        };
        if (!feed()) return 0;
        while (!done && !quit) {
            const int n = t.read(buf, sizeof buf);
            if (n <= 0) break;
            pend.append(buf, n);
            if (!feed()) return 0;
        }
        if (want >= 0 && seen != want && !chunked) return 0;   // обірвалось
        return chunked && !done ? 0 : 200;
    }
    return 0;
}

// ---------- відповідь GitHub ----------
// Значення ключа після позиції from: рядок у лапках або число. Без розбору всього JSON.
std::string jsonValue(const std::string& body, size_t from, const char* key, size_t until = std::string::npos) {
    const std::string k = std::string("\"") + key + "\"";
    const auto p = body.find(k, from);
    if (p == std::string::npos || p > until) return "";
    auto v = body.find(':', p + k.size());
    if (v == std::string::npos) return "";
    v++;
    while (v < body.size() && (body[v] == ' ' || body[v] == '\n')) v++;
    if (v < body.size() && body[v] == '"') { const auto e = body.find('"', v + 1); return e == std::string::npos ? "" : body.substr(v + 1, e - v - 1); }
    auto e = v;
    while (e < body.size() && (isdigit((unsigned char)body[e]) || body[e] == '-')) e++;
    return body.substr(v, e - v);
}

struct Asset { std::string url, sha; long long size = 0; };
bool findAsset(const std::string& body, const char* name, Asset& a) {
    for (size_t p = 0; (p = body.find("\"name\"", p)) != std::string::npos; p += 6) {
        if (jsonValue(body, p, "name") != name) continue;
        const auto end = body.find("\"browser_download_url\"", p);
        if (end == std::string::npos) return false;
        a.url = jsonValue(body, end, "browser_download_url");
        a.size = atoll(jsonValue(body, p, "size", end).c_str());
        a.sha = jsonValue(body, p, "digest", end);
        if (a.sha.rfind("sha256:", 0) == 0) a.sha.erase(0, 7); else a.sha.clear();
        return !a.url.empty() && a.size > 0;
    }
    return false;
}

// Один файл: у update/<назва>.part, звірити розмір і SHA-256, тоді — update/<назва>
bool download(const char* name, const Asset& a) {
    const std::string part = std::string(dir) + "/" + name + ".part", done = std::string(dir) + "/" + name;
    FILE* f = fopen(part.c_str(), "wb");
    if (!f) return false;
    Sha256Context sha; sha256ContextCreate(&sha);
    long long n = 0;
    const int status = get(a.url, "application/octet-stream", [&](const char* d, size_t k) {
        if (fwrite(d, 1, k, f) != k) return false;
        sha256ContextUpdate(&sha, d, k);
        n += k; got += k;
        return !quit.load();
    });
    fclose(f);
    u8 hash[SHA256_HASH_SIZE]; sha256ContextGetHash(&sha, hash);
    char hex[SHA256_HASH_SIZE * 2 + 1];
    for (int i = 0; i < SHA256_HASH_SIZE; i++) snprintf(hex + i * 2, 3, "%02x", hash[i]);
    const bool ok = status == 200 && n == a.size && (a.sha.empty() || a.sha == hex);
    sys::log("update: %s HTTP %d, %lld of %lld bytes%s", name, status, n, a.size, ok ? "" : a.sha.empty() || a.sha == hex ? ", failed" : ", checksum mismatch");
    if (!ok) { remove(part.c_str()); return false; }
    remove(done.c_str());
    return rename(part.c_str(), done.c_str()) == 0;
}

// Усі файли нової версії. false — щось не вийшло, завантажене прибираємо.
bool fetchRelease(const std::string& body, const std::string& tag) {
    Asset as[std::size(kAssets)];
    long long sum = 0;
    for (size_t i = 0; i < std::size(kAssets); i++) {
        if (!findAsset(body, kAssets[i], as[i])) { sys::log("update: release has no %s, install by hand", kAssets[i]); return false; }
        sum += as[i].size;
    }
    mkdir(dir, 0777);
    got = 0; total = sum; state = Downloading;
    for (size_t i = 0; i < std::size(kAssets); i++) {
        const long long before = got;
        bool ok = false;
        for (int tries = 0; tries < 4 && !ok && !quit; tries++) {   // з'єднання з GitHub часом рветься посеред файлу — той самий файл ще раз
            if (tries) svcSleepThread(1'000'000'000ULL * tries);
            got = before;
            ok = download(kAssets[i], as[i]);
        }
        if (!ok) { clearDir(); return false; }
    }
    if (FILE* f = fopen(readyFile, "w")) { fprintf(f, "%s\n", tag.c_str()); fclose(f); } else { clearDir(); return false; }
    mutexLock(&mx); ready = tag; mutexUnlock(&mx);
    sys::log("update: %s downloaded and verified", tag.c_str());
    return true;
}

void run(void* arg) {
    const bool manual = arg != nullptr;
    sys::onCore(1);                                      // завантаження й SHA-256 — не на ядрі меню
    // після старту інтернет може з'явитися не одразу: чекаємо до 10 хвилин; ручна перевірка — не чекає
    for (int i = 0; i < 600 && !manual && !hurry && !quit && !sys::net().connected; i++) svcSleepThread(1'000'000'000ULL);
    State result = Failed;
    if (!quit && sys::net().connected && net::up()) {
        if (R_SUCCEEDED(sslInitialize(3))) {
            std::string body;
            int status = 0;
            for (const char* path : apiPaths) {
                body.clear();
                status = get(std::string("https://") + apiHost + path, "application/vnd.github+json",
                             [&](const char* d, size_t k) { body.append(d, k); return body.size() < 1024 * 1024; });
                if (status != 404) break;                      // 404 — у цьому репозиторії релізів нема, пробуємо наступний
            }
            std::string tag = status == 200 ? jsonValue(body, 0, "tag_name") : "";
            sys::log("update check: HTTP %d, latest %s", status, tag.empty() ? "-" : tag.c_str());
            if (status == 200 || status == 404) {              // 404 — релізів ще нема
                if (!tag.empty() && tag[0] == 'v') tag.erase(0, 1);
                save(long(time(nullptr)), tag.empty() ? "-" : tag);
                mutexLock(&mx); latest = tag; mutexUnlock(&mx);
                if (!tag.empty()) saveNews(body, tag);
                if (tag.empty() || compare(tag, NXS_VERSION) <= 0) result = Latest;
                else result = fetchRelease(body, tag) ? Ready : quit ? Idle : DownloadFailed;
            }
            sslExit();
        }
        net::down();
    }
    state = result;
}

bool interrupted = false;                                 // перевірку обірвав сон чи системне вікно — потім почати знову
bool runManual = false;                                   // поточна перевірка — з налаштувань (не чекає на інтернет)

void spawn(bool manual) {
    if (state == Checking || state == Downloading || state == Ready) return;
    if (live) { threadWaitForExit(&worker); threadClose(&worker); live = false; }
    quit = hurry = false;
    runManual = manual;
    triedAt = armGetSystemTick();
    state = Checking;
    if (R_SUCCEEDED(threadCreate(&worker, run, manual ? (void*)1 : nullptr, nullptr, 0x10000, 0x3B, -2))) {
        if (R_SUCCEEDED(threadStart(&worker))) { live = true; return; }
        threadClose(&worker);
    }
    state = Failed;
}

bool moveTo(const std::string& from, const char* to) {
    remove(to);
    return rename(from.c_str(), to) == 0;
}
bool copyTo(const std::string& from, const char* to) {
    FILE* in = fopen(from.c_str(), "rb");
    if (!in) return false;
    const std::string tmp = std::string(to) + ".tmp";
    FILE* out = fopen(tmp.c_str(), "wb");
    bool ok = out != nullptr;
    char buf[65536];
    for (size_t n; ok && (n = fread(buf, 1, sizeof buf, in)) > 0;) ok = fwrite(buf, 1, n, out) == n;
    fclose(in);
    if (out) ok = fclose(out) == 0 && ok;
    return ok && moveTo(tmp, to);
}
}

// Автоматична перевірка раз на добу. Меню живе, доки ввімкнена консоль, тож питаємо не лише на старті, а й щоразу, як воно
// повертається на екран (resume).
static void daily() {
    if (state == Checking || state == Downloading || state == Ready || state == Installed) return;
    const long now = long(time(nullptr)), when = checkedAt;
    std::string known;
    mutexLock(&mx); known = latest; mutexUnlock(&mx);
    if (now > when && now - when < kDay && compare(known, NXS_VERSION) <= 0) return;   // уже перевіряли сьогодні, новішої немає
    if (triedAt && armTicksToNs(armGetSystemTick() - triedAt) / 1'000'000'000ULL < kRetry) return;
    spawn(false);
}

void start() {
    static bool once = false;
    if (once) return;
    once = true;
    long when = 0; char tag[40] = {};
    if (FILE* f = fopen(stateFile, "r")) { if (fscanf(f, "%ld %39s", &when, tag) < 1) when = 0; fclose(f); }
    if (tag[0] && strcmp(tag, "-") != 0) latest = tag;
    checkedAt = when;
    char have[40] = {};
    if (FILE* f = fopen(readyFile, "r")) { if (fscanf(f, "%39s", have) != 1) have[0] = 0; fclose(f); }
    if (have[0] && compare(have, NXS_VERSION) > 0) { ready = have; state = Ready; return; }   // уже завантажено — чекає на «Встановити»
    struct stat st;
    if (stat(dir, &st) == 0) clearDir();                   // стара чи недокачана версія
    daily();
}

void checkNow() { hurry = true; spawn(true); }

long checked() { return checkedAt; }

State status() { return State(state.load()); }

int progress() { const long long t = total; return t > 0 ? int(got * 100 / t) : 0; }

void stop() {
    if (!live) return;
    quit = true;
    threadWaitForExit(&worker);
    threadClose(&worker);
    live = false;
}

// Мережа меню на час сну й системних вікон закрита (див. App::pauseNet): обірвати перевірку, потім почати її знову.
void pause() {
    if (!live) return;
    const bool busy = state == Checking || state == Downloading;
    stop();
    if (busy) { interrupted = true; state = Idle; }
}

void resume() {
    if (interrupted) { interrupted = false; spawn(runManual); }
    else daily();
}

std::string available() {
    mutexLock(&mx);
    const std::string v = latest;
    mutexUnlock(&mx);
    return !v.empty() && compare(v, NXS_VERSION) > 0 ? v : "";
}

std::string readyVersion() {
    mutexLock(&mx);
    const std::string v = state == Ready ? ready : "";
    mutexUnlock(&mx);
    return v;
}

News news(const char* lang) {
    News out;
    FILE* f = fopen(newsFile, "r");
    if (!f) return out;
    std::vector<std::string> own, en;
    const std::string mine = std::string(lang) + " ";
    char buf[1024];
    while (fgets(buf, sizeof buf, f)) {
        std::string l = buf;
        while (!l.empty() && l.back() == '\n') l.pop_back();
        if (l[0] == '=') out.version = l.substr(1);
        else if (l.rfind(mine, 0) == 0) own.push_back(l.substr(mine.size()));
        else if (l.rfind("en ", 0) == 0) en.push_back(l.substr(3));
    }
    fclose(f);
    out.lines = own.empty() ? std::move(en) : std::move(own);
    return out;
}

bool install() {
    if (state != Ready) return false;
    const std::string base = std::string(dir) + "/";
    bool ok = true;
    struct stat st;
    // спершу копії (onyxloader потрібен у двох місцях), потім переміщення: завантажене зникає з update/ лише наприкінці
    for (const Part& p : kParts) {
        if (!p.need && stat(p.dest, &st) != 0) continue;
        const bool last = &p == &kParts[4] || strcmp(p.asset, "onyxloader.nsp") != 0;
        const bool r = last ? moveTo(base + p.asset, p.dest) : copyTo(base + p.asset, p.dest);
        sys::log("update: %s -> %s: %s", p.asset, p.dest, r ? "ok" : "FAILED");
        ok &= r;
    }
    clearDir();
    state = ok ? Installed : DownloadFailed;
    return ok;
}
}
