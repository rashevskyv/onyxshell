#pragma once
#include <switch.h>
#include <atomic>
#include <set>
#include <string>
#include <vector>

namespace saves {
// Чиє збереження: профілю, а з порожнім uid — спільне для всієї консолі (Animal Crossing, 1-2-Switch)
struct Profile {
    u64 id; AccountUid uid; std::string game, user;
    u64 save=0;                        // збереження із SaveRef; 0 — знайти
    bool shared() const { return !accountUidIsValid(&uid); }
};
bool backupGame(const Profile& profile);                            // копія на прохання: збереження профілю і спільне, що є
bool restore(const Profile& profile,const std::string& path);      // поточне спершу копіюється

struct SaveRef { u64 game, save; AccountUid user; };
std::vector<SaveRef> consoleSaves();   // усі збереження профілів і спільні, за один прохід

// Копія без вікон. stop обриває її за один блок: гра не відкриє збереження, поки воно відкрите тут.
enum class Made { Copied, Unchanged, NoSave, Space, Stopped, Failed };
// keepDays > 0 — автокопія: після вдалої прибирає свої зайві; 0 — на прохання користувача
Made copy(const Profile& profile,int keepDays,const std::atomic<bool>& stop);

// Усі копії збережень на SD-карті: свої, Kefir Hub і DBI
enum class Source { Onyx, KefirAuto, Other, Dbi };
struct Found {
    u64 game=0, size=0;
    char type=0;                       // A — профілю, D — консолі, решту див. saveindex::parseName
    AccountUid user{};                 // порожній у спільного
    bool known=false;                  // у файлі є дані про збереження; без них відновити не можна
    std::string path, date, folder;    // date — РРРРММДДггххсс, folder — назва гри з теки
    Source source=Source::Other;
    bool automatic=false, broken=false;
    bool shared() const { return type=='D'; }
};
std::vector<Found> all(const std::atomic<bool>& stop,const std::vector<Found>& before);   // before — минулий список, щоб не відкривати ті самі архіви
std::vector<Found> list(const Profile& profile);                    // копії однієї гри: цього профілю і спільні
bool removeCopies(const std::vector<std::string>& paths);           // false — якісь лишились

std::set<u64> due();                   // ігри, які запускали, а копії ще не зроблено
void setDue(u64 game,bool on);
bool excluded(u64 game);
void setExcluded(u64 game,bool on);
}
