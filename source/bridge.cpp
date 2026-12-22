#include "bridge.hpp"
#include "bridge_files.hpp"
#include "bridge_progress.hpp"
#include "net.hpp"
#include <switch.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>
#include <turbojpeg.h>
#include <atomic>
#include <mutex>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <algorithm>

namespace bridge {
namespace {
constexpr char keyPath[] = "sdmc:/config/onyxshell/bridge.key";
constexpr size_t maxBuild = 16 * 1024 * 1024;
// Прийнята збірка чекає тут на згоду; ресурси далі стають як .nro.new — їх поставить ядро на старті
constexpr char candidate[] = "sdmc:/config/onyxshell/bridge.part";
constexpr char coreCandidate[] = "sdmc:/config/onyxshell/bridge.core.part";
constexpr char staged[] = "sdmc:/config/onyxshell/onyxshell.nro.new";
constexpr char coreFile[] = "sdmc:/atmosphere/contents/0100000000001000/exefs.nsp";
constexpr char coreBackup[] = "sdmc:/config/onyxshell/onyxcore.nsp.previous";
constexpr int port = 49736;
Thread worker;
int listener = -1;
std::atomic<bool> quit{false}, available{false}, trusted{false};
alignas(16) u8 secret[16];
bool hasSecret = false;
std::atomic<u64> pairUntil{0};
std::atomic<bool> enrolled{false};
unsigned pin = 0;
unsigned attempts = 0;
std::mutex lock;
std::string command;
Bytes response;
bool picture = false;
std::atomic<uint64_t> activePrompt{0};
uint64_t sequence=0;
u64 clockMs() { return armTicksToNs(armGetSystemTick()) / 1000000; }

bool equalMac(const u8* a, const u8* b) {
    volatile unsigned diff = 0;
    for (int i = 0; i < 32; ++i) diff = diff | (a[i] ^ b[i]);
    return diff == 0;
}
bool nonblock(int fd) {
    return fcntl(fd, F_SETFL, O_NONBLOCK) == 0;
}
bool transfer(int fd, void* ptr, size_t size, bool write, u64 timeout, bool update=false) {
    const size_t total=size;
    auto p = static_cast<u8*>(ptr);
    const u64 until = clockMs() + timeout;
    while (size && !quit && available && clockMs() < until) {
        pollfd ev{fd, short(write ? POLLOUT : POLLIN), 0};
        int rc = poll(&ev, 1, 80);
        if (!rc) continue;
        if (rc < 0 || !(ev.revents & ev.events)) return false;
        size_t n = std::min<size_t>(size, 65536);
        auto done = write ? send(fd, p, n, 0) : recv(fd, p, n, 0);
        if (done < 0 && (errno == EWOULDBLOCK || errno == EINTR)) continue;
        if (done <= 0) return false;
        size -= done;
        if (update) copyMeter.advance(CopyKind::Update,total-size);
        p += done;
    }
    return !size;
}

// One request per TCP connection. Each direction has its own Fernet key.
// Binary Fernet frames omit base64. Authenticate before decrypting.
Bytes seal(const u8* key, Bytes data) {
    u8 pad = 16 - data.size() % 16;
    data.insert(data.end(), pad, pad);
    Bytes out(25 + data.size() + 32);
    out[0] = 0x80;
    u64 timestamp = time(nullptr);
    for (int i = 8; i; --i) { out[i] = u8(timestamp); timestamp >>= 8; }
    randomGet(out.data()+9, 16);
    Aes128CbcContext aes;
    aes128CbcContextCreate(&aes, key+16, out.data()+9, true);
    aes128CbcEncrypt(&aes, out.data()+25, data.data(), data.size());
    hmacSha256CalculateMac(out.data()+out.size()-32, key, 16, out.data(), out.size()-32);
    return out;
}
Bytes unseal(const u8* key, const Bytes& buf) {
    if (buf.size() < 73 || buf[0] != 0x80 || (buf.size()-57)%16) return {};
    u8 mac[32];
    hmacSha256CalculateMac(mac, key, 16, buf.data(), buf.size()-32);
    if (!equalMac(mac, buf.data()+buf.size()-32)) return {};
    Bytes data(buf.size()-57);
    Aes128CbcContext aes;
    aes128CbcContextCreate(&aes, key+16, buf.data()+9, false);
    aes128CbcDecrypt(&aes, data.data(), buf.data()+25, data.size());
    u8 pad = data.back();
    if (!pad || pad > 16 || !std::all_of(data.end()-pad, data.end(), [pad](u8 v){return v==pad;})) return {};
    data.resize(data.size()-pad);
    return data;
}

Bytes error(const char* msg) {
    Bytes out{1};
    out.insert(out.end(), msg, msg + strlen(msg));
    return out;
}
Bytes compress(const Bytes& rgba) {
    if (rgba.size() != 1280*720*4) return error("Frame unavailable");
    tjhandle tj = tjInitCompress();
    if (!tj) return error("JPEG unavailable");
    unsigned char* buf = nullptr;
    unsigned long len = 0;
    int result = tjCompress2(tj, rgba.data(), 1280, 0, 720, TJPF_RGBA, &buf, &len,
                             TJSAMP_444, 90, TJFLAG_BOTTOMUP);
    Bytes out{0};
    if (!result && buf) out.insert(out.end(), buf, buf+len);
    else out = error("JPEG failed");
    tjFree(buf);
    tjDestroy(tj);
    return out;
}

// Збірка з ПК — два файли разом: "OXB1", розмір ядра (u32), ядро з меню (onyxcore.nsp), контейнер ресурсів (onyxshell.nro)
constexpr size_t packHead = 8;

bool validCore(const u8* data, size_t size) {                  // PFS0 з main (NSO) і main.npdm саме нашого ядра
    if (size < 0x100 || memcmp(data, "PFS0", 4)) return false;
    u32 count, names;
    memcpy(&count, data+4, 4); memcpy(&names, data+8, 4);
    if (count != 2 || names > 0x1000) return false;
    const size_t table = 16+24*count, body = table+names;
    if (body > size) return false;
    bool code = false, meta = false;
    for (u32 i = 0; i < count; ++i) {
        u64 off, len; u32 name;
        memcpy(&off, data+16+24*i, 8); memcpy(&len, data+24+24*i, 8); memcpy(&name, data+32+24*i, 4);
        if (off > size-body || len > size-body-off || name >= names || !memchr(data+table+name, 0, names-name)) return false;
        const char* title = reinterpret_cast<const char*>(data+table+name);
        const u8* file = data+body+off;
        if (!strcmp(title, "main")) code = len > 0x100 && !memcmp(file, "NSO0", 4);
        else if (!strcmp(title, "main.npdm") && len >= 0x80 && !memcmp(file, "META", 4) && !memcmp(file+0x20, "onyxcore", 9)) {
            u32 aci; u64 id;
            memcpy(&aci, file+0x70, 4);
            if (aci > len || len-aci < 0x18 || memcmp(file+aci, "ACI0", 4)) return false;
            memcpy(&id, file+aci+0x10, 8);
            meta = id == 0x0100000000001000ULL;
        }
    }
    return code && meta;
}
bool validResources(const u8* data, size_t size) {             // .nro з назвою оболонки й romfs до самого кінця файла
    if (size < 0x80 || memcmp(data+16, "NRO0", 4)) return false;
    u32 off;
    memcpy(&off, data+24, 4);
    if (off < 0x80 || size < 56 || off > size-56 || memcmp(data+off,"ASET",4)) return false;
    u64 nacp[2], rom[2];
    memcpy(nacp, data+off+24, 16);
    memcpy(rom, data+off+40, 16);
    size -= off;
    return nacp[0] >= 56 && nacp[0] <= size && nacp[1] == 16384 && nacp[1] <= size-nacp[0] &&
           rom[0] >= nacp[0]+nacp[1] && rom[0] < size && rom[1] && rom[1] == size-rom[0] &&
           !memcmp(data+off+nacp[0], "Onyx Shell", 11);
}
bool writeVerified(const char* path, const u8* data, size_t size) {
    FILE* f = fopen(path,"wb");
    if (!f) return false;
    bool ok = fwrite(data,1,size,f)==size;
    if (fclose(f) || !ok) return false;
    u8 hash[32],stored[32];
    sha256CalculateHash(hash,data,size);
    f=fopen(path,"rb");
    if (!f) return false;
    Sha256Context ctx;
    sha256ContextCreate(&ctx);
    Bytes block(65536);
    size_t n,total=0;
    while ((n=fread(block.data(),1,block.size(),f))) {
        sha256ContextUpdate(&ctx,block.data(),n);
        total+=n;
    }
    ok=!ferror(f) && total==size;
    fclose(f);
    sha256ContextGetHash(&ctx,stored);
    return ok && equalMac(hash,stored);
}
bool saveBuild(const u8* data, size_t size, std::string& digest) {
    if (size <= packHead || size > maxBuild || memcmp(data,"OXB1",4) || access(staged,F_OK)==0) return false;
    u32 core;
    memcpy(&core, data+4, 4);
    if (core >= size-packHead) return false;
    const u8* nsp = data+packHead; const u8* nro = nsp+core;
    const size_t rest = size-packHead-core;
    if (!validCore(nsp,core) || !validResources(nro,rest)) return false;
    if (!writeVerified(coreCandidate,nsp,core) || !writeVerified(candidate,nro,rest)) { dropBuild(); return false; }
    u8 hash[32];
    sha256CalculateHash(hash,data,size);
    const char hex[] = "0123456789abcdef";
    for (u8 v : hash) { digest += hex[v>>4]; digest += hex[v&15]; }
    return true;
}

Bytes callUI(const std::string& op, bool prompt=false) {
    {
        std::lock_guard guard(lock);
        if (!command.empty()) return error("UI busy");
        if (prompt) activePrompt=++sequence;
        command = op;
        response.clear();
        picture = false;
    }
    u64 until = clockMs()+(prompt?45000:2500);
    while (!quit && available && clockMs()<until) {
        Bytes result;
        bool image;
        {
            std::lock_guard guard(lock);
            image = picture;
            result.swap(response);
        }
        if (!result.empty()) return image ? compress(result) : result;
        svcSleepThread(4'000'000);
    }
    std::lock_guard guard(lock);
    activePrompt=0;
    command.clear();
    return error("UI unavailable or confirmation expired");
}
Bytes handle(const Bytes& data) {
    if (data.empty() || quit || !available) return error("Unavailable");
    if (pairing()) return error("Pairing in progress");
    if (data[0] == 1) {
        // Approved chunks continue while the confirmation dialog fades out.
        if (data.size()<7 || memcmp(data.data()+1,"chunk",6)) {
            auto ready=callUI("files_ready");
            if (ready.empty() || ready.front()) return ready;
        }
        return fileRequest(data,[](const std::string& action,const std::string& detail) {
            if (trusted) return true;
            auto answer=callUI("confirm "+action+" "+detail,true);
            return answer==Bytes{0,'O','K'};
        });
    }
    if (data[0] == 0) {
        // Reserve the single pending file before writing. Only a local
        // confirmation in the UI may promote this file to .new.
        Bytes ready = callUI("can_update");
        if (ready.empty() || ready.front()) return ready;
        std::string digest;
        if (!saveBuild(data.data()+1,data.size()-1,digest)) return error("Invalid build, pending update or SD write failed");
        return callUI("update "+digest);
    }
    if (data.size()>64) return error("Bad command");
    std::string op(data.begin(),data.end());
    if (op.starts_with("watch ") || op=="game_attach" || op=="game_detach") return callUI(op,true);
    if (op=="ram" || op=="clear_cache" || op=="game_info") return callUI(op);
    if (op == "log shell" || op == "log loader" || op == "log overlay") {
        std::string path="sdmc:/config/onyxshell/"+op.substr(4)+".log";
        FILE* f=fopen(path.c_str(),"rb");
        if (!f) return error("Log unavailable");
        fseek(f,0,SEEK_END);
        long end=ftell(f);
        fseek(f,std::max(0L,end-32768L),SEEK_SET);
        Bytes log(32769);
        log.resize(1+fread(log.data()+1,1,32768,f));
        fclose(f);
        return log;
    }
    if (op=="status" || op=="screen" || op=="restart" || op=="inspect" || op=="device" ||
        op=="config" || op=="profiles" || op=="library" || op.starts_with("key ") ||
        op.starts_with("set ") || op.starts_with("scroll ") || op.starts_with("view ") ||
        op.starts_with("profile ") || op.starts_with("system ") || op.starts_with("save ") ||
        op.starts_with("card "))
        return callUI(op);
    return error("Unknown operation");
}
// RFC 7919 ffdhe2048. SPL accepts 256-byte big-endian operands.
constexpr u8 group[256] = {
    0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xad,0xf8,0x54,0x58,0xa2,0xbb,0x4a,0x9a,
    0xaf,0xdc,0x56,0x20,0x27,0x3d,0x3c,0xf1,0xd8,0xb9,0xc5,0x83,0xce,0x2d,0x36,0x95,
    0xa9,0xe1,0x36,0x41,0x14,0x64,0x33,0xfb,0xcc,0x93,0x9d,0xce,0x24,0x9b,0x3e,0xf9,
    0x7d,0x2f,0xe3,0x63,0x63,0x0c,0x75,0xd8,0xf6,0x81,0xb2,0x02,0xae,0xc4,0x61,0x7a,
    0xd3,0xdf,0x1e,0xd5,0xd5,0xfd,0x65,0x61,0x24,0x33,0xf5,0x1f,0x5f,0x06,0x6e,0xd0,
    0x85,0x63,0x65,0x55,0x3d,0xed,0x1a,0xf3,0xb5,0x57,0x13,0x5e,0x7f,0x57,0xc9,0x35,
    0x98,0x4f,0x0c,0x70,0xe0,0xe6,0x8b,0x77,0xe2,0xa6,0x89,0xda,0xf3,0xef,0xe8,0x72,
    0x1d,0xf1,0x58,0xa1,0x36,0xad,0xe7,0x35,0x30,0xac,0xca,0x4f,0x48,0x3a,0x79,0x7a,
    0xbc,0x0a,0xb1,0x82,0xb3,0x24,0xfb,0x61,0xd1,0x08,0xa9,0x4b,0xb2,0xc8,0xe3,0xfb,
    0xb9,0x6a,0xda,0xb7,0x60,0xd7,0xf4,0x68,0x1d,0x4f,0x42,0xa3,0xde,0x39,0x4d,0xf4,
    0xae,0x56,0xed,0xe7,0x63,0x72,0xbb,0x19,0x0b,0x07,0xa7,0xc8,0xee,0x0a,0x6d,0x70,
    0x9e,0x02,0xfc,0xe1,0xcd,0xf7,0xe2,0xec,0xc0,0x34,0x04,0xcd,0x28,0x34,0x2f,0x61,
    0x91,0x72,0xfe,0x9c,0xe9,0x85,0x83,0xff,0x8e,0x4f,0x12,0x32,0xee,0xf2,0x81,0x83,
    0xc3,0xfe,0x3b,0x1b,0x4c,0x6f,0xad,0x73,0x3b,0xb5,0xfc,0xbc,0x2e,0xc2,0x20,0x05,
    0xc5,0x8e,0xf1,0x83,0x7d,0x16,0x83,0xb2,0xc6,0xf3,0x4a,0x26,0xc1,0xb2,0xef,0xfa,
    0x88,0x6b,0x42,0x38,0x61,0x28,0x5c,0x97,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
};
void enroll(int fd, const u8* nonce) {
    const u64 expires=pairUntil.load();
    if (!expires || clockMs()>=expires) return;
    alignas(16) u8 remote[256], local[256], shared[256], exponent[32], base[256]{};
    if (!transfer(fd,remote,256,false,3000)) return;
    base[255]=2;
    if (memcmp(remote,base,256)<0) return;
    memcpy(base,group,256);
    base[255]-=2;
    if (memcmp(remote,base,256)>0) return;
    memset(base,0,sizeof(base));
    base[255]=2;
    randomGet(exponent,sizeof(exponent));
    exponent[0]|=0x80;
    exponent[31]&=0xfe;
    if (R_FAILED(splUserExpMod(base,group,exponent,sizeof(exponent),local)) ||
        R_FAILED(splUserExpMod(remote,group,exponent,sizeof(exponent),shared))) return;
    u8 proof[32], expected[32], key[32];
    if (!transfer(fd,local,256,true,3000) || !transfer(fd,proof,32,false,3000)) return;
    std::unique_lock guard(lock);
    if (expires!=pairUntil || clockMs()>=expires || quit || !available) return;
    char digits[5];
    snprintf(digits,sizeof(digits),"%04u",pin);
    HmacSha256Context h;
    hmacSha256ContextCreate(&h,nonce,16);
    hmacSha256ContextUpdate(&h,shared,256);
    hmacSha256ContextUpdate(&h,remote,256);
    hmacSha256ContextUpdate(&h,local,256);
    hmacSha256ContextUpdate(&h,digits,4);
    hmacSha256ContextGetMac(&h,key);
    hmacSha256CalculateMac(expected,key,32,"pc",2);
    if (!equalMac(proof,expected)) {
        if (++attempts>=3) pairUntil=0;
        return;
    }
    const std::string tmp=std::string(keyPath)+".tmp", old=std::string(keyPath)+".old";
    FILE* f=fopen(tmp.c_str(),"wb");
    if (!f) return;
    const bool ok=fwrite(key,1,16,f)==16;
    if (fclose(f) || !ok) { remove(tmp.c_str()); return; }
    remove(old.c_str());
    if (paired() && rename(keyPath,old.c_str())) { remove(tmp.c_str()); return; }
    if (rename(tmp.c_str(),keyPath)) { rename(old.c_str(),keyPath); return; }
    remove(old.c_str());
    abortUpload();
    memcpy(secret,key,16);
    hasSecret=true;
    pairUntil=0;
    enrolled=true;
    guard.unlock();
    hmacSha256CalculateMac(expected,key,32,"switch",6);
    transfer(fd,expected,32,true,1000);
}
void session(int fd) {
    // Per-connection challenges, mutual proof before allocating a build buffer.
    u8 seed[37]={'O','N','X','1',0}, proof[32], peer[32], key[32];
    randomGet(seed+5,16);
    auto derive=[&](u8 label,u8* out) {
        seed[4]=label;
        hmacSha256CalculateMac(out,secret,sizeof(secret),seed,sizeof(seed));
    };
    auto rx=[fd](void* p,size_t n,u64 ms=3000){return transfer(fd,p,n,false,ms);};
    auto tx=[fd](void* p,size_t n){return transfer(fd,p,n,true,10000);};
    if (!tx(seed+5,16) || !rx(seed+21,16)) return;
    if (memcmp(seed+21,"ONYX-PAIR-V2-000",16)==0) { enroll(fd,seed+5); return; }
    if (!hasSecret || pairing() || !rx(peer,32)) return;
    derive(1,proof);
    if (!equalMac(peer,proof)) return;
    derive(2,proof);
    if (!tx(proof,32)) return;
    u32 length;
    if (!rx(&length,4)) return;
    length=ntohl(length);
    if (length<73 || length>maxBuild+96) return;
    Bytes packet(length);
    // Only a UI deployment can exceed the largest encrypted SD chunk.
    const bool update=length>1024*1024+2048+96;
    if (update) copyMeter.start(CopyKind::Update,"onyxshell.nro",length);
    if (!transfer(fd,packet.data(),length,false,60000,update)) {
        if (update) copyMeter.finish(CopyKind::Update,false);
        return;
    }
    derive(3,key);
    Bytes request=unseal(key,packet);
    if (request.empty()) {
        if (update) copyMeter.finish(CopyKind::Update,false);
        return;
    }
    Bytes{}.swap(packet);
    auto result=handle(request);
    if (update) copyMeter.finish(CopyKind::Update,!result.empty() && !result.front());
    derive(4,key);
    auto answer=seal(key,std::move(result));
    length=htonl(answer.size());
    if (tx(&length,4)) tx(answer.data(),answer.size());
}
void serve(void*) {
    while (!quit) {
        if (!available || pairing()) abortUpload();
        else expireUpload();
        pollfd ev{listener,POLLIN,0};
        if (poll(&ev,1,100)<=0 || !(ev.revents&POLLIN)) continue;
        sockaddr_in addr{};
        socklen_t n=sizeof(addr);
        int fd=accept(listener,reinterpret_cast<sockaddr*>(&addr),&n);
        if (fd<0) continue;
        const u32 ip=ntohl(addr.sin_addr.s_addr);
        if (available && ((ip>>24)==10 || (ip>>20)==0xac1 || (ip>>16)==0xc0a8) && nonblock(fd)) session(fd);
        close(fd);
    }
}
} // namespace

bool paired() { return access(keyPath,F_OK)==0; }
bool active() { return listener>=0; }
void allow(bool value) { available=value; if (!value) cancelPair(); }
void trust(bool value) { trusted=value; }
bool pairing() { return pairUntil.load()>clockMs(); }
bool pairedNow() { return enrolled.exchange(false); }
void cancelPair() { pairUntil=0; }
void beginPair() {
    std::lock_guard guard(lock);
    pin=randomGet64()%10000;
    attempts=0;
    pairUntil=clockMs()+120000;
}
std::string pairCode() {
    std::lock_guard guard(lock);
    if (!pairing()) return {};
    char digits[5];
    snprintf(digits,sizeof(digits),"%04u",pin);
    return digits;
}
bool start() {
    if (active()) return true;
    FILE* f=fopen(keyPath,"rb");
    hasSecret=f && fread(secret,1,sizeof(secret),f)==sizeof(secret);
    if (f) fclose(f);
    if (!net::up()) return false;
    quit=false;
    available=false;
    listener=socket(AF_INET,SOCK_STREAM,0);
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(port);
    int reuse=1;
    if (listener>=0) setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof(reuse));
    if (listener>=0 && nonblock(listener) && !bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) &&
        !listen(listener,2) && R_SUCCEEDED(threadCreate(&worker,serve,nullptr,nullptr,0x20000,0x32,-2))) {
        if (R_SUCCEEDED(threadStart(&worker))) return true;
        threadClose(&worker);
    }
    if (listener>=0) close(listener);
    listener=-1;
    net::down();
    return false;
}
void stop() {
    cancelPair();
    if (!active()) return;
    available=false;
    quit=true;
    threadWaitForExit(&worker);
    enrolled=false;
    activePrompt=0;
    abortUpload();
    copyMeter.abort();
    threadClose(&worker);
    close(listener);
    listener=-1;
    net::down();
    memset(secret,0,sizeof(secret));
    command.clear();
    Bytes{}.swap(response);
    dropBuild();
}
bool updatePending() { return access(staged,F_OK)==0; }
void dropBuild() { remove(candidate); remove(coreCandidate); }
bool applyBuild() {
    if (updatePending() || access(candidate,F_OK) || access(coreCandidate,F_OK)) return false;
    remove(coreBackup);
    if (rename(coreFile,coreBackup)) return false;
    if (rename(coreCandidate,coreFile)==0) {
        if (rename(candidate,staged)==0) return true;
        remove(coreFile);
    }
    rename(coreBackup,coreFile);
    return false;
}
void forget() { stop(); remove(keyPath); remove("sdmc:/config/onyxshell/bridge.key.old"); remove("sdmc:/config/onyxshell/bridge.key.tmp"); }
std::string take() {
    std::lock_guard guard(lock);
    std::string result;
    result.swap(command);
    return result;
}
uint64_t approvalId() { return activePrompt.load(); }
void resolve(uint64_t id,const std::string& text,bool ok) {
    std::lock_guard guard(lock);
    if (!id || activePrompt!=id) return;
    activePrompt=0;
    response.assign(1,ok?0:1);
    response.insert(response.end(),text.begin(),text.end());
}
void reply(const std::string& text,bool ok) {
    std::lock_guard guard(lock);
    activePrompt=0;
    response.assign(1,ok?0:1);
    response.insert(response.end(),text.begin(),text.end());
}
void screenshot(Bytes pixels) {
    std::lock_guard guard(lock);
    picture=true;
    response=std::move(pixels);
}
} // namespace bridge
