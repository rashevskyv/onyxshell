#include "save_zip.hpp"
#include "save_index.hpp"
#include "sys.hpp"
#include <minizip/zip.h>
#include <minizip/unzip.h>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <mutex>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>

namespace saves {
namespace {
constexpr char root[]="sdmc:/dumps";
constexpr char extraName[]=".dbi_save_extra";
constexpr char infoName[]=".dbi_save_info.ini";
constexpr size_t block=65536;
constexpr char indexPath[]="sdmc:/config/onyxshell/saves.txt";
constexpr s64 minFree=1LL<<30;            // менше гігабайта вільно — нових копій не робимо
using Stop=const std::atomic<bool>*;      // nullptr — не переривати
bool stopped(Stop stop) { return stop && stop->load(); }

std::string readText(const char* path) {
    std::string text;
    if (FILE* f=fopen(path,"rb")) {
        char buf[4096];
        for (size_t n;(n=fread(buf,1,sizeof buf,f))>0;) text.append(buf,n);
        fclose(f);
    }
    return text;
}
std::mutex indexLock;
saveindex::Index& index() {               // читається раз: міняє його лише цей процес. Тільки під indexLock
    static saveindex::Index x=[] {
        auto text=readText(indexPath);
        if (text.empty()) text=readText((std::string(indexPath)+".new").c_str());   // обірвалось між видаленням і перейменуванням
        return saveindex::parse(text);
    }();
    return x;
}
template<class F> void changeIndex(F change) {
    std::lock_guard lock(indexLock);
    auto& x=index();
    const auto before=saveindex::format(x);
    change(x);
    const auto text=saveindex::format(x);
    if (text==before) return;
    const auto tmp=std::string(indexPath)+".new";
    FILE* f=fopen(tmp.c_str(),"wb");
    if (!f) return;
    bool ok=fwrite(text.data(),1,text.size(),f)==text.size();
    if (fclose(f)!=0) ok=false;
    if (!ok) { remove(tmp.c_str()); return; }
    remove(indexPath);                    // на SD rename поверх наявного файлу не працює
    rename(tmp.c_str(),indexPath);
}
std::string keyOf(const Profile& p) { return saveindex::key(p.id,p.uid.uid[0],p.uid.uid[1]); }

// Файл копії й теки, що після нього спорожніли (rmdir непорожню не чіпає)
bool dropFile(const std::string& path) {
    if (remove(path.c_str()) && access(path.c_str(),F_OK)==0) return false;
    auto dir=path.substr(0,path.rfind('/'));
    for (int i=0;i<2 && dir.size()>strlen(root) && !dir.compare(0,strlen(root),root);++i) {
        if (rmdir(dir.c_str())) break;
        dir=dir.substr(0,dir.rfind('/'));
    }
    return true;
}
std::string titleId(u64 id) {
    char buf[17];
    snprintf(buf,sizeof buf,"%016llX",(unsigned long long)id);
    return buf;
}
std::string gameFolder(const Profile& p) {
    std::string name;
    for (unsigned char c:p.game) {
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || (c==' ' && !name.empty()))
            name+=c;
        if (name.size()==200) break;
    }
    while (!name.empty() && name.back()==' ') name.pop_back();
    return name.empty() ? titleId(p.id) : name;
}
u8 typeOf(const Profile& p) { return p.shared() ? FsSaveDataType_Device : FsSaveDataType_Account; }
Result openSave(FsFileSystem& fs,const Profile& p,bool write) {
    FsSaveDataAttribute a{};
    a.application_id=p.id; a.uid=p.uid; a.save_data_type=typeOf(p);
    return write ? fsOpenSaveDataFileSystem(&fs,FsSaveDataSpaceId_User,&a) : fsOpenReadOnlySaveDataFileSystem(&fs,FsSaveDataSpaceId_User,&a);
}
bool matches(const Profile& p,const FsSaveDataAttribute& a) {
    return a.application_id==p.id && a.save_data_type==typeOf(p) &&
        !a.save_data_index && !a.save_data_rank && !memcmp(&p.uid,&a.uid,sizeof p.uid);
}
bool metadata(const Profile& p,FsSaveDataExtraData& extra) {
    u64 save=p.save;
    if (!save) for (const auto& s:consoleSaves()) if (s.game==p.id && !memcmp(&s.user,&p.uid,sizeof p.uid)) save=s.save;
    if (!save || R_FAILED(fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(&extra,sizeof extra,FsSaveDataSpaceId_User,save))) return false;
    memset(extra.unused,0,sizeof extra.unused);
    return matches(p,extra.attr) && extra.data_size>0;
}
bool readExtra(unzFile z,FsSaveDataExtraData& extra) {
    if (unzLocateFile(z,extraName,1)!=UNZ_OK && unzLocateFile(z,"/.dbi_save_extra",1)!=UNZ_OK) return false;
    unz_file_info64 entry{};
    if (unzGetCurrentFileInfo64(z,&entry,nullptr,0,nullptr,0,nullptr,0)!=UNZ_OK ||
        entry.uncompressed_size!=sizeof extra || unzOpenCurrentFile(z)!=UNZ_OK) return false;
    int n=unzReadCurrentFile(z,&extra,sizeof extra);
    return unzCloseCurrentFile(z)==UNZ_OK && n==sizeof extra;
}
bool owner(unzFile z,const Profile& p) {
    FsSaveDataExtraData extra{};
    return readExtra(z,extra) && matches(p,extra.attr);
}
bool safe(const std::string& name) {
    if (name.empty() || name.size()+2>=FS_MAX_PATH || name.find_first_of("\\:")!=name.npos) return false;
    size_t start=0;
    for (int depth=0;depth<32;++depth) {
        auto end=name.find('/',start);
        auto part=name.substr(start,end-start);
        if (part.empty() || part=="." || part==".." || part.size()>255) return false;
        if (end==name.npos) return true;
        start=end+1;
    }
    return false;
}
// Вміст теки збереження, пачками: кожен запит до fs коштує часу
Result listDir(FsFileSystem& fs,const std::string& path,u32 options,std::vector<FsDirectoryEntry>& out) {
    FsDir d{};
    Result rc=fsFsOpenDirectory(&fs,path.c_str(),FsDirOpenMode_ReadDirs|FsDirOpenMode_ReadFiles|options,&d);
    if (R_FAILED(rc)) return rc;
    constexpr size_t batch=32;
    for (;;) {
        const size_t had=out.size();
        s64 n=0;
        out.resize(had+batch);
        rc=fsDirRead(&d,&n,batch,out.data()+had);
        out.resize(had+(R_SUCCEEDED(rc) ? n : 0));
        if (R_FAILED(rc) || !n || out.size()>8190) break;
    }
    fsDirClose(&d);
    return rc;
}

// Збереження журнальоване: непідтверджені зміни не можуть перевищити розмір журналу (у Hades 6 МБ на 58 МБ даних),
// а підтвердити можна, лише коли жоден файл не відкрито на запис. Тож пишемо частинами.
class Target {
    static constexpr s64 entryCost=32768;                     // запис у таблиці файлів і заокруглення до блока
    FsFileSystem& fs;
    s64 limit,pending=0;
    std::set<std::string> folders;                            // уже створені: по кожен файл не питаємо знову
    bool room(s64 bytes) const { return pending+bytes<=limit; }
    bool entry() { if (!room(entryCost) && !commit()) return false; pending+=entryCost; return true; }
public:
    Target(FsFileSystem& f,s64 journal):fs(f),limit(std::max<s64>(journal/2,entryCost+block)) {}
    static bool step(const char* what,const std::string& path,Result rc) {
        if (R_FAILED(rc)) sys::log("save write: %s %s 0x%X",what,path.c_str(),rc);
        return R_SUCCEEDED(rc);
    }
    bool commit() { pending=0; return step("commit","/",fsFsCommit(&fs)); }

    // Теки на шляху; остання — теж, якщо шлях закінчується на «/»
    bool makeFolders(const std::string& path) {
        for (auto i=path.find('/',1);i!=path.npos;i=path.find('/',i+1)) {
            const auto dir=path.substr(0,i);
            if (!folders.insert(dir).second) continue;
            if (!entry() || !step("folder",dir,fsFsCreateDirectory(&fs,dir.c_str()))) return false;
        }
        return true;
    }
    // Один файл архіву (уже відкритий)
    bool writeFile(unzFile z,const std::string& path,u64 size,std::vector<u8>& buffer) {
        if (!entry() || !step("create",path,fsFsCreateFile(&fs,path.c_str(),size,0))) return false;
        for (u64 offset=0;offset<size;) {
            if (!room(block) && !commit()) return false;
            FsFile file{};
            if (!step("open",path,fsFsOpenFile(&fs,path.c_str(),FsOpenMode_Write,&file))) return false;
            bool ok=true;
            while (ok && offset<size && room(block)) {
                const int n=unzReadCurrentFile(z,buffer.data(),std::min<u64>(block,size-offset));
                ok=n>0 && step("write",path,fsFileWrite(&file,offset,buffer.data(),n,0));
                if (ok) { offset+=n; pending+=block; }
            }
            if (ok) ok=step("flush",path,fsFileFlush(&file));
            fsFileClose(&file);
            if (!ok) return false;
        }
        return true;
    }
    // Спорожнити збереження: корінь видалити не можна, лише те, що в ньому
    bool clear() {
        std::vector<FsDirectoryEntry> list;
        if (!step("list","/",listDir(fs,"/",FsDirOpenMode_NoFileSize,list))) return false;
        for (const auto& e:list) {
            const auto path=std::string("/")+e.name;
            if (!step("delete",path,e.type==FsDirEntryType_Dir ? fsFsDeleteDirectoryRecursively(&fs,path.c_str()) : fsFsDeleteFile(&fs,path.c_str()))) return false;
        }
        return commit();
    }
};

// Pass one validates every path, size, profile and CRC. Pass two writes the
// files into the mounted save.
bool unpack(unzFile z,const Profile& p,u64 capacity,Target* destination,Stop stop=nullptr) {
    if (!owner(z,p) || unzGoToFirstFile(z)!=UNZ_OK) return false;
    std::vector<u8> buffer(block);
    std::set<std::string> seen;
    int files=0,rc=UNZ_OK;
    while (rc==UNZ_OK) {
        if (stopped(stop)) return false;
        char raw[FS_MAX_PATH+2]{};
        unz_file_info64 entry{};
        if (unzGetCurrentFileInfo64(z,&entry,raw,sizeof raw,nullptr,0,nullptr,0)!=UNZ_OK ||
            !entry.size_filename || entry.size_filename>=sizeof raw || strlen(raw)!=entry.size_filename ||
            (entry.flag&1) || seen.size()>=8192) return false;
        std::string name=raw+(raw[0]=='/');
        bool dir=!name.empty() && name.back()=='/';
        if (dir) name.pop_back();
        if (!safe(name) || !seen.insert(name).second) return false;
        if (name!=infoName && name!=extraName) {
            if (name==".nx_save_meta.bin" || entry.uncompressed_size>capacity || (dir && entry.uncompressed_size)) return false;
            capacity-=entry.uncompressed_size;
            std::string path="/"+name;
            if (destination && !destination->makeFolders(dir ? path+"/" : path)) return false;
            if (!dir) {
                if (unzOpenCurrentFile(z)!=UNZ_OK) return false;
                bool ok=true;
                if (destination) ok=destination->writeFile(z,path,entry.uncompressed_size,buffer);
                else for (u64 offset=0;ok && offset<entry.uncompressed_size;) {
                    const int n=stopped(stop) ? 0 : unzReadCurrentFile(z,buffer.data(),std::min<u64>(block,entry.uncompressed_size-offset));
                    ok=n>0;
                    offset+=std::max(n,0);
                }
                if (unzCloseCurrentFile(z)!=UNZ_OK || !ok) return false;
                ++files;
            }
        }
        rc=unzGoToNextFile(z);
    }
    return rc==UNZ_END_OF_LIST_OF_FILE && files>0;
}

bool begin(zipFile z,const char* name) {
    return zipOpenNewFileInZip(z,name,nullptr,nullptr,0,nullptr,0,nullptr,Z_DEFLATED,1)==ZIP_OK;
}
bool put(zipFile z,const char* name,const void* data,unsigned size) {
    if (!begin(z,name)) return false;
    bool ok=!size || zipWriteInFileInZip(z,data,size)==ZIP_OK;
    return zipCloseFileInZip(z)==ZIP_OK && ok;
}
bool pack(zipFile z,FsFileSystem& fs,int& files,Stop stop) {
    std::vector<std::string> dirs{"/"};
    std::vector<u8> buffer(block);
    int entries=0;
    while (!dirs.empty()) {
        std::string dir=dirs.back();
        dirs.pop_back();
        std::vector<FsDirectoryEntry> list;
        if (R_FAILED(listDir(fs,dir,0,list))) return false;
        for (const auto& e:list) {
            auto path=dir+e.name;
            if (stopped(stop) || ++entries>8190 || !safe(path.substr(1)) || path.substr(1)==extraName ||
                path.substr(1)==infoName || path.substr(1)==".nx_save_meta.bin") return false;
            if (e.type==FsDirEntryType_Dir) {
                dirs.push_back(path+"/");
                if (!put(z,dirs.back().c_str(),nullptr,0)) return false;
                continue;
            }
            FsFile file{};
            if (e.file_size<0 || e.file_size>=0xffffffffLL ||
                R_FAILED(fsFsOpenFile(&fs,path.c_str(),FsOpenMode_Read,&file))) return false;
            ++files;
            bool ok=begin(z,path.c_str());
            for (s64 off=0;ok && off<e.file_size;) {
                u64 got=0,n=std::min<s64>(block,e.file_size-off);
                ok=!stopped(stop) && R_SUCCEEDED(fsFileRead(&file,off,buffer.data(),n,0,&got)) && got==n &&
                    zipWriteInFileInZip(z,buffer.data(),n)==ZIP_OK;
                off+=n;
            }
            fsFileClose(&file);
            if (zipCloseFileInZip(z)!=ZIP_OK || !ok) return false;
        }
    }
    return true;
}

// Архів цілий і належить цьому збереженню
bool intact(const Profile& p,const FsSaveDataExtraData& extra,const std::string& path,Stop stop=nullptr) {
    auto z=unzOpen(path.c_str());
    const bool ok=z && unpack(z,p,extra.data_size,nullptr,stop);
    if (z) unzClose(z);
    return ok;
}

// keepDays > 0 — автокопія. Невдала не лишає по собі нічого, зокрема порожніх тек.
Made writeCopy(FsFileSystem& fs,const Profile& p,const FsSaveDataExtraData& extra,int keepDays,Stop stop,std::string* file) {
    time_t now=time(nullptr);
    std::string dest,stamp;
    auto base=std::string(root)+"/"+gameFolder(p);
    mkdir(root,0777);
    mkdir(base.c_str(),0777);
    for (int i=0;i<60;++i,++now) {
        tm local{};
        if (!localtime_r(&now,&local)) return Made::Failed;
        char date[32],timecode[32];
        strftime(date,sizeof date,"%Y%m%d",&local);
        strftime(timecode,sizeof timecode,"%Y%m%d%H%M%S",&local);
        auto day=base+"/"+date;
        mkdir(day.c_str(),0777);
        dest=day+"/"+titleId(p.id)+(p.shared() ? "_D_" : "_A_")+timecode+"_0.zip";
        if (access(dest.c_str(),F_OK)==0) continue;
        strftime(date,sizeof date,"%Y-%m-%d %H:%M:%S",&local);
        stamp=date;
        break;
    }
    if (stamp.empty()) return Made::Failed;
    std::string tmp=dest+".partial";
    auto z=zipOpen(tmp.c_str(),APPEND_STATUS_CREATE);
    if (!z) { dropFile(tmp); return Made::Failed; }
    std::string info="TitleId="+titleId(p.id)+"\nTitleName="+p.game+"\nBackupDate="+stamp+
        "\nAccount="+(p.shared() ? "Device" : p.user)+"\nSpace=User";
    int files=0;
    bool ok=pack(z,fs,files,stop) && put(z,infoName,info.data(),info.size()) && put(z,extraName,&extra,sizeof extra);
    const bool empty=ok && !files;                    // гра ще нічого не зберегла
    if (zipClose(z,nullptr)!=ZIP_OK) ok=false;
    if (ok && !empty) ok=intact(p,extra,tmp,stop);
    if (!ok || empty || stopped(stop) || access(dest.c_str(),F_OK)==0 || rename(tmp.c_str(),dest.c_str())) {
        dropFile(tmp);
        return stopped(stop) ? Made::Stopped : empty ? Made::NoSave : Made::Failed;
    }
    if (file) *file=dest;
    changeIndex([&](saveindex::Index& x) {
        const auto key=keyOf(p);
        std::erase_if(x.files,[](const auto& f) { return access(f.path.c_str(),F_OK)!=0; });   // прибрані іншими програмами
        x.files.push_back({key,dest,keepDays>0});
        x.last[key]={extra.commit_id,dest};
        if (keepDays>0) for (const auto& old:saveindex::expired(x,key,keepDays))
            if (old!=dest && dropFile(old)) saveindex::forget(x,old);
    });
    return Made::Copied;
}
Made backup(const Profile& p,const FsSaveDataExtraData& extra,int keepDays=0,Stop stop=nullptr,std::string* file=nullptr) {
    FsFileSystem fs{};
    if (const Result rc=openSave(fs,p,false); R_FAILED(rc)) { sys::log("save copy %016lX: open 0x%X",p.id,rc); return Made::Failed; }
    const auto made=writeCopy(fs,p,extra,keepDays,stop,file);
    fsFsClose(&fs);
    return made;
}
} // namespace

std::vector<SaveRef> consoleSaves() {
    std::vector<SaveRef> out;
    FsSaveDataInfoReader reader{};
    if (R_FAILED(fsOpenSaveDataInfoReader(&reader,FsSaveDataSpaceId_User))) return out;
    std::vector<FsSaveDataInfo> info(32);
    for (s64 n=0;R_SUCCEEDED(fsSaveDataInfoReaderRead(&reader,info.data(),info.size(),&n)) && n>0;)
        for (s64 i=0;i<n;++i) {
            const auto& s=info[i];
            const bool shared=!accountUidIsValid(&s.uid);
            if (s.save_data_type==(shared ? FsSaveDataType_Device : FsSaveDataType_Account) && !s.save_data_index && !s.save_data_rank)
                out.push_back({s.application_id,s.save_data_id,s.uid});
        }
    fsSaveDataInfoReaderClose(&reader);
    return out;
}

bool backupGame(const Profile& p) {
    bool made=false,failed=false;
    for (const auto& r:consoleSaves()) {
        const bool shared=!accountUidIsValid(&r.user);
        if (r.game!=p.id || (!shared && memcmp(&r.user,&p.uid,sizeof p.uid))) continue;
        const Profile one{p.id,r.user,p.game,shared ? "" : p.user,r.save};
        FsSaveDataExtraData extra{};
        const auto result=metadata(one,extra) ? backup(one,extra) : Made::Failed;
        if (result==Made::Copied) made=true;
        else if (result!=Made::NoSave) failed=true;              // порожнє збереження — не помилка, якщо є друге
    }
    return made && !failed;
}

namespace {
// Копія, у якій уже є саме цей стан збереження; порожньо — такої немає
std::string copyOf(const Profile& p,const FsSaveDataExtraData& extra) {
    std::lock_guard lock(indexLock);
    const auto& last=index().last;
    const auto it=last.find(keyOf(p));
    return it!=last.end() && it->second.commit==extra.commit_id && access(it->second.path.c_str(),F_OK)==0 ? it->second.path : "";
}
void remember(const Profile& p,const std::string& path) {     // збереження тепер таке, як у цій копії
    FsSaveDataExtraData extra{};
    if (metadata(p,extra)) changeIndex([&](saveindex::Index& x) { x.last[keyOf(p)]={extra.commit_id,path}; });
}
// Замінити вміст збереження архівом; порожній шлях — лише спорожнити. touched — збереження вже змінено.
bool replace(const Profile& p,const FsSaveDataExtraData& extra,const std::string& path,bool& touched) {
    if (!path.empty() && !intact(p,extra,path)) return false;  // спершу цілий архів, і лише тоді чіпаємо збереження
    FsFileSystem fs{};
    if (!Target::step("mount",path,openSave(fs,p,true))) return false;
    Target t(fs,extra.journal_size);
    touched=true;
    bool ok=t.clear();
    if (ok && !path.empty()) {
        auto z=unzOpen(path.c_str());
        ok=z && unpack(z,p,extra.data_size,&t) && t.commit();
        if (z) unzClose(z);
    }
    fsFsClose(&fs);
    return ok;
}
}

bool restore(const Profile& p,const std::string& path) {
    FsSaveDataExtraData extra{};
    if (!p.id || path.empty() || !metadata(p,extra)) return false;
    std::string safety=copyOf(p,extra);                       // копія поточного прогресу; порожня — гра ще нічого не зберегла
    if (safety.empty() || !intact(p,extra,safety)) {          // така вже є й ціла — другої однакової не робимо
        safety.clear();
        const auto made=backup(p,extra,0,nullptr,&safety);
        if (made!=Made::Copied && made!=Made::NoSave) { sys::log("save restore: no safety copy"); return false; }
    }
    bool touched=false;
    if (replace(p,extra,path,touched)) { remember(p,path); return true; }
    if (touched) {
        const bool back=replace(p,extra,safety,touched);
        if (back && !safety.empty()) remember(p,safety);
        sys::log("save restore: previous save %s (%s)",back ? "is back" : "NOT RETURNED",safety.empty() ? "empty" : safety.c_str());
    }
    return false;
}

Made copy(const Profile& p,int keepDays,const std::atomic<bool>& stop) {
    if (stop) return Made::Stopped;
    FsSaveDataExtraData extra{};
    if (!p.id || !metadata(p,extra)) return Made::NoSave;
    if (!copyOf(p,extra).empty()) return Made::Unchanged;
    s64 available=0;
    if (auto* sd=fsdevGetDeviceFileSystem("sdmc"); !sd || R_FAILED(fsFsGetFreeSpace(sd,"/",&available)) ||
        available<minFree+extra.data_size) return Made::Space;
    if (stop) return Made::Stopped;
    return backup(p,extra,keepDays,&stop);
}

namespace {
using Known=std::unordered_map<std::string,const Found*>;
// Архів, який уже відкривали (той самий файл того самого розміру), удруге не відкриваємо
void walk(const std::string& dir,int depth,Source source,const std::atomic<bool>& stop,const Known& known,std::vector<Found>& out) {
    DIR* d=opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> dirs;
    while (auto* e=readdir(d)) {
        if (stop) break;
        const std::string path=dir+"/"+e->d_name;
        if (e->d_type==DT_DIR) { if (e->d_name[0]!='.') dirs.push_back(path); continue; }
        const auto name=saveindex::parseName(path);
        struct stat st{};
        if (!name || stat(path.c_str(),&st)) continue;
        Found f;
        f.game=name.game; f.type=name.type; f.date=name.date; f.path=path; f.source=source; f.size=u64(st.st_size);
        const auto day=path.rfind('/'), game=path.rfind('/',day-1);           // <гра>/<день>/<файл>
        if (const auto from=path.rfind('/',game-1); from!=path.npos) f.folder=path.substr(from+1,game-from-1);
        if (const auto it=known.find(path); it!=known.end() && it->second->size==f.size) {
            f.user=it->second->user; f.known=it->second->known; f.broken=it->second->broken;
        } else if (auto z=unzOpen(path.c_str())) {
            FsSaveDataExtraData extra{};
            if (readExtra(z,extra)) f.known=matches({f.game,extra.attr.uid,{},{}},extra.attr) && f.type==(accountUidIsValid(&extra.attr.uid) ? 'A' : 'D');
            if (f.known) f.user=extra.attr.uid;
            unzClose(z);
        } else f.broken=true;
        out.push_back(std::move(f));
    }
    closedir(d);
    if (depth>1) for (const auto& sub:dirs) if (!stop) walk(sub,depth-1,source,stop,known,out);
}
void newestFirst(std::vector<Found>& v) { std::sort(v.begin(),v.end(),[](const Found& a,const Found& b) { return a.date>b.date; }); }
}

std::vector<Found> all(const std::atomic<bool>& stop,const std::vector<Found>& before) {
    Known known;
    for (const auto& f:before) known[f.path]=&f;
    std::vector<Found> out;
    walk(root,3,Source::Other,stop,known,out);
    for (const char* dbi:{"sdmc:/switch/DBI/saves","sdmc:/DBISaves"}) walk(dbi,3,Source::Dbi,stop,known,out);

    std::unordered_map<std::string,bool> own;                                 // файл — чи автокопія
    { std::lock_guard lock(indexLock); for (const auto& f:index().files) own[f.path]=f.automatic; }
    const auto kefir=readText("sdmc:/config/kefir/autobackup.txt");           // «<збереження> <позначка> <файл>»
    for (auto& f:out) {
        if (const auto it=own.find(f.path); it!=own.end()) { f.source=Source::Onyx; f.automatic=it->second; }
        else if (f.source==Source::Other && kefir.find(" "+f.path.substr(5)+"\n")!=kefir.npos) { f.source=Source::KefirAuto; f.automatic=true; }
    }
    newestFirst(out);
    return out;
}

std::vector<Found> list(const Profile& p) {
    std::vector<Found> out;
    walk(std::string(root)+"/"+gameFolder(p),2,Source::Other,false,{},out);
    std::erase_if(out,[&](const Found& f) { return f.game!=p.id || !f.known || (!f.shared() && memcmp(&f.user,&p.uid,sizeof p.uid)); });
    newestFirst(out);
    return out;
}

bool removeCopies(const std::vector<std::string>& paths) {
    std::vector<std::string> gone;
    for (const auto& path:paths) if (saveindex::parseName(path) && dropFile(path)) gone.push_back(path);
    changeIndex([&](saveindex::Index& x) { for (const auto& path:gone) saveindex::forget(x,path); });
    return gone.size()==paths.size();
}

std::set<u64> due() {
    std::lock_guard lock(indexLock);
    return {index().due.begin(),index().due.end()};
}
void setDue(u64 game,bool on) { changeIndex([&](saveindex::Index& x) { if (on) x.due.insert(game); else x.due.erase(game); }); }
bool excluded(u64 game) {
    std::lock_guard lock(indexLock);
    return index().off.count(game)>0;
}
void setExcluded(u64 game,bool on) { changeIndex([&](saveindex::Index& x) { if (on) x.off.insert(game); else x.off.erase(game); }); }
} // namespace saves
