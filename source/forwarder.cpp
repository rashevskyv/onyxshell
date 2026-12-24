#include "sys.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unistd.h>

namespace sys {
namespace {
using Bytes = std::vector<u8>;
using Hash = std::array<u8,32>;

Hash hash(const void* ptr, size_t size) {
    Hash result;
    sha256CalculateHash(result.data(),ptr,size);
    return result;
}

struct Manifest {
    char magic[8];
    u64 title;
    u32 length[3], cnmt;
    Hash checksum;
};
struct Record {
    NcmContentMetaHeader header{};
    NcmApplicationMetaExtendedHeader app{};
    NcmContentInfo contents[3]{};
};
static_assert(sizeof(Manifest)==64 && sizeof(Record)==96);

bool checked(Result rc, const char* where) {
    if (R_FAILED(rc)) log("onyxforward %s: 0x%X",where,rc);
    return R_SUCCEEDED(rc);
}

// Public wrapped input blocks for SPL. The actual header key stays in memory.
struct HeaderCipher {
    Aes128XtsContext ctx{};
    bool init() {
        constexpr u8 kekInput[16]={0x1f,0x12,0x91,0x3a,0x4a,0xcb,0xf0,0x0d,0x4c,0xde,0x3a,0xf6,0xd5,0x23,0x88,0x2a};
        constexpr u8 keyInput[32]={
            0x5a,0x3e,0xd8,0x4f,0xde,0xc0,0xd8,0x26,0x31,0xf7,0xe2,0x5d,0x19,0x7b,0xf5,0xd0,
            0x1c,0x9b,0x7b,0xfa,0xf6,0x28,0x18,0x3d,0x71,0xf6,0x4d,0x73,0xf1,0x50,0xb9,0xd2};
        if (!checked(splCryptoInitialize(),"spl")) return false;
        u8 work[48]{};
        Result rc=splCryptoGenerateAesKek(kekInput,0,0,work);
        for (int i=0; i<32 && R_SUCCEEDED(rc); i+=16)
            rc=splCryptoGenerateAesKey(work,keyInput+i,work+16+i);
        if (R_SUCCEEDED(rc)) aes128XtsContextCreate(&ctx,work+16,work+32,true);
        wipe(work,sizeof work);
        splCryptoExit();
        return checked(rc,"header cipher");
    }
    static void wipe(void* p,size_t len) {
        volatile u8* b=static_cast<volatile u8*>(p);
        while (len--) *b++=0;
    }
    ~HeaderCipher() { wipe(&ctx,sizeof ctx); }
    bool encrypt(u8* file) {
        for (unsigned i=0;i<6;++i) {
            aes128XtsContextResetSector(&ctx,i,true);
            alignas(16) u8 block[512];
            if (aes128XtsEncrypt(&ctx,block,file+i*512,512)!=512) return false;
            memcpy(file+i*512,block,512);
        }
        return true;
    }
};

struct Package {
    Bytes data;
    u8* file[3]{};
    Record record{};
    bool load() {
        Manifest m{};
        FILE* f=fopen("romfs:/onyxforward.bin","rb");
        if (!f) return false;
        bool ok=fread(&m,1,sizeof m,f)==sizeof m && !memcmp(m.magic,"ONYXFWD1",8)
            && m.title==kAppSlotId && m.length[2]==0xe00 && m.cnmt>=40 && m.cnmt<=288;
        size_t total=0;
        for (auto len:m.length) {
            if (len<0xe00 || len>0x400000 || len%512) ok=false;
            total+=len;
        }
        if (ok) {
            data.resize(total);
            ok=fread(data.data(),1,total,f)==total && fgetc(f)==EOF && hash(data.data(),total)==m.checksum;
        }
        fclose(f);
        if (!ok) return false;
        HeaderCipher cipher;
        if (!cipher.init()) return false;
        file[0]=data.data();
        file[1]=file[0]+m.length[0];
        file[2]=file[1]+m.length[1];
        auto* meta=file[2];
        auto* pfs=meta+0xc20;
        auto* cnmt=pfs+m.cnmt;
        if (memcmp(pfs,"PFS0",4) || memcmp(cnmt,&m.title,8)) return false;
        record.header.extended_header_size=sizeof record.app;
        record.header.content_count=3;
        record.app.patch_id=kAppSlotId+0x800;
        constexpr u8 kinds[]={NcmContentType_Program,NcmContentType_Control,NcmContentType_Meta};
        constexpr u8 ncaTypes[]={0,2,1};
        for (int i=0;i<3;++i) {
            if (memcmp(file[i]+0x200,"NCA3",4) || file[i][0x205]!=ncaTypes[i] ||
                memcmp(file[i]+0x210,&m.title,8)) return false;
            if (i==2) {
                // Rebuild the CNMT digest and both levels of the metadata partition.
                sha256CalculateHash(cnmt+160,cnmt,160);
                sha256CalculateHash(meta+0xc00,pfs,m.cnmt+192);
                sha256CalculateHash(meta+0x408,meta+0xc00,32);
                sha256CalculateHash(meta+0x280,meta+0x400,512);
            }
            if (!cipher.encrypt(file[i])) return false;
            Hash digest=hash(file[i],m.length[i]);
            auto& info=record.contents[(i+1)%3];
            memcpy(&info.content_id,digest.data(),16);
            info.size_low=m.length[i];
            info.content_type=kinds[i];
            if (i<2) {
                u8* entry=cnmt+48+56*i;
                memcpy(entry,digest.data(),32);
                memcpy(entry+32,&info,sizeof info);
            }
        }
        return true;
    }
};

struct Install {
    NcmContentStorage sd{};
    NcmContentMetaDatabase db{}, internal{};
    Service manager{};
    NcmContentMetaKey key{kAppSlotId,0,NcmContentMetaType_Application,NcmContentInstallType_Full,{}};
    Package package;
    bool created[3]{}, staged=false, success=false;

    ~Install() {
        if (!success) {
            // Never remove existing content or leave committed metadata pointing at missing files.
            bool clean=!staged || (checked(ncmContentMetaDatabaseRemove(&db,&key),"undo metadata") &&
                                    checked(ncmContentMetaDatabaseCommit(&db),"commit undo"));
            if (clean) for (int i=2;i>=0;--i) if (created[i])
                checked(ncmContentStorageDelete(&sd,&package.record.contents[(i+1)%3].content_id),"undo content");
        }
        serviceClose(&manager);
        ncmContentStorageClose(&sd);
        ncmContentMetaDatabaseClose(&db);
        ncmContentMetaDatabaseClose(&internal);
    }

    int lookup(NcmContentMetaDatabase& database) {
        NcmContentMetaKey out{};
        s32 total=0, count=0;
        if (!checked(ncmContentMetaDatabaseList(&database,&total,&count,&out,1,NcmContentMetaType_Unknown,
            kAppSlotId,kAppSlotId,kAppSlotId,NcmContentInstallType_Full),"lookup")) return -1;
        return total;
    }

    bool store(int i) {
        const auto& info=package.record.contents[(i+1)%3];
        const auto* id=&info.content_id;
        bool present=false;
        if (!checked(ncmContentStorageHas(&sd,&present,id),"check content")) return false;
        if (present) return true;
        NcmPlaceHolderId tmp{};
        if (!checked(ncmContentStorageGeneratePlaceHolderId(&sd,&tmp),"allocate") ||
            !checked(ncmContentStorageCreatePlaceHolder(&sd,id,&tmp,info.size_low),"reserve")) return false;
        created[i]=checked(ncmContentStorageWritePlaceHolder(&sd,&tmp,0,package.file[i],info.size_low),"write") &&
                   checked(ncmContentStorageRegister(&sd,id,&tmp),"register");
        if (!created[i]) checked(ncmContentStorageDeletePlaceHolder(&sd,&tmp),"discard");
        return created[i];
    }

    // Встановлений запис — наш Onyx Box попередньої версії: та сама будова (програма, оформлення, метадані, той самий
    // номер оновлення) і назва «Onyx Box» в оформленні
    bool ours(const Record& r) {
        if (r.header.content_count!=3 || r.header.extended_header_size!=sizeof r.app || r.app.patch_id!=kAppSlotId+0x800) return false;
        auto data=std::make_unique<NsApplicationControlData>();
        u64 size=0;
        if (R_FAILED(nsGetApplicationControlData(NsApplicationControlSource_Storage,kAppSlotId,data.get(),sizeof *data,&size))
            || size<sizeof(NacpStruct)) return false;
        return nacpName(data->nacp)=="Onyx Box";
    }

    // Оновлення без проміжку, коли Onyx Box зламаний: нові файли — поруч зі старими; потім один запис метаданих
    // перемикає систему на них (обірветься до нього — лишається стара робоча версія); лише тоді старі файли видаляються.
    bool upgrade(const Record& old) {
        log("onyxforward: updating installed Onyx Box");
        for (int i=0;i<3;++i) if (!store(i)) return false;
        if (!checked(ncmContentMetaDatabaseSet(&db,&key,&package.record,sizeof(Record)),"update metadata") ||
            !checked(ncmContentMetaDatabaseCommit(&db),"commit update")) return false;
        for (bool& c:created) c=false;                       // нові файли вже в роботі: при збої їх не прибирати
        for (auto& info:old.contents) {
            bool reused=false;
            for (auto& now:package.record.contents) reused|=!memcmp(&now.content_id,&info.content_id,sizeof info.content_id);
            if (!reused) checked(ncmContentStorageDelete(&sd,&info.content_id),"remove old content");
        }
        return true;
    }

    bool run() {
        if (!checked(ncmOpenContentMetaDatabase(&internal,NcmStorageId_BuiltInUser),"internal") ||
            !checked(ncmOpenContentMetaDatabase(&db,NcmStorageId_SdCard),"SD database") ||
            !checked(ncmOpenContentStorage(&sd,NcmStorageId_SdCard),"SD storage")) return false;
        if (lookup(internal)!=0) return false;
        int found=lookup(db);
        if (found<0 || found>1) return false;
        bool registered=false;
        NsApplicationRecord rows[32]{};
        for (s32 pos=0,n=0;;pos+=n) {
            if (!checked(nsListApplicationRecord(rows,32,pos,&n),"list records")) return false;
            if (!n) break;
            for (int i=0;i<n;++i) if (rows[i].application_id==kAppSlotId) registered=true;
        }
        if (!found && registered) return false;
        if (!package.load()) { log("onyxforward invalid or unavailable template"); return false; }
        if (found) {
            Record existing{}; u64 len=0;
            if (!checked(ncmContentMetaDatabaseGet(&db,&key,&len,&existing,sizeof existing),"identity") || len!=sizeof existing)
                return false;
            if (memcmp(&existing,&package.record,len)) {
                // Інша версія. Наш попередній Onyx Box — оновити; чужу програму з тим самим номером — не чіпати
                if (!ours(existing)) { log("onyxforward title conflict, keeping installed content"); return false; }
                if (!upgrade(existing)) return false;
            } else {
                for (auto& info:existing.contents) {
                    bool has=false;
                    if (R_FAILED(ncmContentStorageHas(&sd,&has,&info.content_id)) || !has) return false;
                }
                if (registered) return true;
            }
        }
        if (!checked(nsGetApplicationManagerInterface(&manager),"manager")) return false;
        if (!found) {
            for (int i=0;i<3;++i) if (!store(i)) return false;
            if (lookup(db)!=0 || lookup(internal)!=0) return false;
            if (!checked(ncmContentMetaDatabaseSet(&db,&key,&package.record,sizeof(Record)),"metadata")) return false;
            staged=true;
            if (!checked(ncmContentMetaDatabaseCommit(&db),"commit")) return false;
        }
        struct { u8 event; u8 pad[7]; u64 id; } in{3,{},kAppSlotId};
        struct { NcmContentMetaKey key; u64 storage; } ref{key,NcmStorageId_SdCard};
        success=checked(serviceDispatchIn(&manager,16,in,
            .buffer_attrs={SfBufferAttr_In | SfBufferAttr_HipcMapAlias},
            .buffers={{&ref,sizeof ref}}),"push application record");
        return success;
    }
};

std::atomic<bool> installed{false};
} // namespace

bool forwarderReady() { return installed.load(); }

void prepareForwarder() {
    if (!checked(ncmInitialize(),"NCM")) return;
    {
        Install job;
        installed=job.run();
    }
    ncmExit();
    log("onyxforward %s",forwarderReady()?"ready":"unavailable");
}

// This is the SHA-256 of the previous onyxloader_app.nsp, not the stock Kefir title.
void restoreKefir() {
    constexpr auto marker="sdmc:/config/onyxshell/forward.ready";
    if (!forwarderReady() || access(marker,F_OK)) return;
    constexpr Hash legacy={0x71,0x6E,0x1D,0xF6,0x37,0xC4,0xDD,0xFE,0xB9,0x23,0xE3,0x7E,0xDA,0x88,0x35,0x81,0x47,0x95,0x18,0x5F,0xDD,0x82,0x6E,0x1E,0xF2,0xEE,0x91,0x23,0xF8,0xB5,0x54,0x09};
    for (const char* suffix:{"",".off"}) {
        const auto path=std::string("sdmc:/atmosphere/contents/05C838DF22834000/exefs.nsp")+suffix;
        const auto backup=std::string("sdmc:/config/onyxshell/legacy-kefir.nsp")+suffix+".bak";
        if (access(path.c_str(),F_OK)) continue;
        if (!access(backup.c_str(),F_OK)) { log("Kefir migration: backup exists"); return; }
        FILE* f=fopen(path.c_str(),"rb");
        if (!f) return;
        Bytes bytes(256*1024);
        size_t n=fread(bytes.data(),1,bytes.size(),f);
        bool match=feof(f) && !ferror(f) && hash(bytes.data(),n)==legacy;
        fclose(f);
        if (!match) { log("Kefir migration: unknown override, kept"); continue; }
        if (rename(path.c_str(),backup.c_str())) { log("Kefir migration deferred"); return; }
        log("Kefir migration: saved previous onyxloader override");
    }
    remove(marker);
}
} // namespace sys
