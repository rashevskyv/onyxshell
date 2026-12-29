#include "i18n.hpp"
#include <unordered_map>
#include <string_view>
#include <cstdarg>
#include <cstdio>

namespace i18n {

static int cur = 0;

// { український рядок, англійський }. Ключі мають збігатися з текстом у коді літера в літеру.
static const char* const EN[][2] = {
    { "Підключити геймпад", "Pair a controller" },
    { "Помилка сполучення", "Pairing failed" },
    { "Недостатньо оперативної пам’яті", "Out of RAM" },
    { "Вичерпано системні ресурси", "System resources exhausted" },
    { "Не вдалося підготувати завантажувач Onyx Box", "Could not prepare the Onyx Box loader" },
    { "Служба керування іграми недоступна", "Game management service unavailable" },
    { "Не вдалося перевірити видалення", "Could not verify removal" },
    { "Гра залишилась у бібліотеці", "Game still in library" },
    { "Для 32-бітних NRO потрібен Onyx Box", "32-bit NROs require Onyx Box" },
    { "У збірці немає hbl32", "This build lacks hbl32" },
    { "Немає відповіді від Onyx Core", "Onyx Core did not respond" },
    { "Помилка запуску гри", "Game launch failed" },
    { "Не вдалося створити процес гри", "Could not create game process" },
    { "Не вдалося відновити запис гри", "Game record recovery failed" },
    { "Перенесення не підтверджено", "Could not verify transfer" },
    { "Помилка перенесення гри", "Game transfer failed" },
    { "Помилка видалення компонента", "Component removal failed" },
    { "Збереження", "Save data" },
    { "Вибери профіль", "Choose a profile" },
    { "Створити резервну копію", "Back up save data" },
    { "Відновити", "Restore" },
    { "Поточний прогрес спершу буде збережено окремо.", "Your current progress will be backed up first." },
    { "Резервні копії", "Backups" },
    { "Автокопії збережень", "Automatic save backups" },
    { "Після закриття гри, якщо збереження змінилося", "After you close a game, if its save has changed" },
    { "Зберігати на гру", "Keep per game" },
    { "Останні дні, коли в неї грали: по копії на день", "The last days you played it, one backup per day" },
    { "%d день", "%d day" },
    { "%d днів", "%d days" },
    { "Зробити копії зараз", "Back up now" },
    { "Зробити копію", "Back up" },
    { "Зупинити копіювання", "Stop backing up" },
    { "Усього", "Total" },
    { "Місце на SD-карті", "Space on the SD card" },
    { "Kefir Hub і DBI", "Kefir Hub and DBI" },
    { "Kefir Hub або DBI", "Kefir Hub or DBI" },
    { "Копій ще немає", "No backups yet" },
    { "Ігри", "Games" },
    { "%d копія", "%d backup" },
    { "%d копій", "%d backups" },
    { "авто", "auto" },
    { "пошкоджена", "damaged" },
    { "Автокопії цієї гри", "Automatic backups for this game" },
    { "Копії", "Backups" },
    { "Видалити всі копії гри", "Delete all backups of this game" },
    { "Видалити всі копії?", "Delete all backups?" },
    { "Видалити копію?", "Delete this backup?" },
    { "Профілю цієї копії немає на консолі", "Its profile is not on this console" },
    { "Відновити її можна в Kefir Hub", "You can restore it in Kefir Hub" },
    { "Спільне збереження", "Shared save" },
    { "спільна", "shared" },
    { "Не вдалося видалити копію", "Could not delete the backup" },
    { "Мало місця на SD-карті: копію збережень не зроблено", "Low SD card space: saves were not backed up" },
    { "Не вдалося скопіювати збереження «%s»", "Could not back up the save of “%s”" },
    { "Нових копій: %d", "New backups: %d" },
    { "Усі збереження вже скопійовано", "All saves are already backed up" },
    { "Збереження відновлено", "Save data restored" },
    { "Резервну копію створено", "Backup created" },
    { "Склад", "Contents" }, { "Консоль", "Console" },
    { "Базова гра", "Base game" }, { "Оновлення", "Update" }, { "Дані гри", "Game data" },
    { "Не вдалося прочитати склад гри", "Could not read game contents" },
    { "Зараз тут", "Current location" }, { "Вільно %s", "%s free" },
    { "Перенести гру?", "Move game?" }, { "Перенести", "Move" },
    { "Місце призначення — %s. Не виймай SD-карту.", "Moving to %s. Keep the SD card inserted." },
    { "Перенесення гри…", "Moving game…" }, { "Видалення…", "Deleting…" },
    { "Гру перенесено", "Game moved" }, { "Недостатньо вільного місця", "Not enough free space" },
    { "Не вимикай консоль і не виймай SD-карту.", "Keep the console on and the SD card inserted." },
    { "Базова гра й збереження залишаться.", "The base game and save data will be kept." },
    { "Компонент видалено", "Component deleted" },
    { "Компонент видалено, але частина файлів залишилась", "Component removed. Some files could not be deleted." },
    { "Склад гри змінився. Спробуй ще раз.", "Game contents changed. Try again." },
    { "Спочатку закрий гру", "Close the game first" },
    { "Системна", "System default" }, { "Не вдалося зберегти мову", "Could not save language" },
    { "Мова зміниться під час наступного запуску", "Language will change on next launch" },
    { "Створити колекцію", "Create collection" },
    { "Нова колекція", "New collection" },
    { "Назва колекції", "Collection name" },
    { "Така назва вже є", "Name already in use" },
    { "Змінити склад", "Edit contents" },
    { "Перейменувати", "Rename" },
    { "Видалити колекцію", "Delete collection" },
    { "Видалити лише колекцію?", "Delete just this collection?" },
    { "Додати до колекції", "Add to collection" }, { "Додати в Усі ігри", "Add to All games" }, { "Прибрати з Усіх ігор", "Remove from All games" },
    { "Додано в Усі ігри", "Added to All games" }, { "Прибрано з Усіх ігор", "Removed from All games" }, { "Додати homebrew…", "Add homebrew…" },
    { "Закріпити", "Pin to top" }, { "Відкріпити", "Unpin" }, { "Закріплено", "Pinned to top" }, { "Відкріплено", "Unpinned" },
    { "Homebrew в «Усіх іграх»", "Homebrew in All games" }, { "Вигляд вкладки", "Tab layout" }, { "Перемістити вкладку", "Move tab" }, { "Перемістити", "Move" }, { "Вкладка", "Tab" }, { "Вигляд вкладки «%s»", "Layout of «%s»" }, { "Лише для цієї вкладки", "This tab only" }, { "Розкладка", "Layout" },
    { "Те саме, що «Вигляд вкладки» на головному екрані", "Same as “Tab layout” on the home screen" },
    { "Спільний вигляд для всіх вкладок", "Shared layout for all tabs" }, { "Ці вкладки мають свій вигляд; A — прибрати його", "These tabs have their own layout; press A to remove it" },
    { "Напис «Грає» на значку гри", "“Playing” label on the game icon" },
    { "1 ряд", "1 row" }, { "2 ряди", "2 rows" }, { "3 ряди", "3 rows" }, { "Сітка", "Grid" }, { "Гортання", "Scrolling" }, { "Убік", "Sideways" }, { "Вниз", "Down" },
    { "Список", "List" }, { "Деталі", "Details" }, { "%.1f МБ", "%.1f MB" }, { "%d год %d хв", "%d h %d min" }, { "%d хв", "%d min" },
    { "Прибрати з колекції", "Remove from collection" },
    { "Не вдалося зберегти колекції", "Could not save collections" },
    { "Додати ігри та Homebrew", "Add games and homebrew" },
    { "Готово", "Done" },
    { "Додано", "Added" },
    { "За назвою", "Name" },
    { "Останній запуск", "Last played" },
    { "Час у грі", "Play time" },
    { "Вибрано", "Selected" },
    { "Грає", "Playing" }, { "Нова", "New" }, { "Як усюди", "Same as everywhere" },
 { "Оновлення · %d%%", "Update · %d%%" },
    { "Onyx Shell ще не встановлено як HOME-меню (немає atmosphere/contents/0100000000001000/exefs.nsp).", "Onyx Shell isn't installed as the HOME menu yet (atmosphere/contents/0100000000001000/exefs.nsp is missing)." },
    { "Усі ігри", "All games" }, { "Тут поки порожньо", "Nothing here yet" },
    { "Бібліотека", "Library" }, { "Головна вкладка", "Main tab" },
    { "Розмір плиток", "Tile size" }, { "Малі", "Small" }, { "Звичайні", "Normal" }, { "Великі", "Large" },
    { "Прочитати значення з RAM гри?", "Read a game RAM value?" },
    { "Видалити з SD-карти?", "Delete from SD card?" },
    { "Перемістити на SD-карті?", "Move on SD card?" },
    { "Створити папку?", "Create folder?" },
    { "Перезаписати файл?", "Overwrite file?" },
    { "Створити файл?", "Create file?" },
    { "Дозволити", "Allow" },
    { "Підключитися до гри?", "Attach to game?" },
    { "Відключитися від гри?", "Detach from game?" },
    { "Atmosphère може активувати чити з SD-карти.", "Atmosphère may activate cheats from the SD card." },
    { "Це зупинить спостереження й активні чити.", "This stops monitoring and active cheats." },
    { "Сортування", "Sort" },
    { "Bluetooth-аудіо", "Bluetooth Audio" }, { "Ім’я не збігається", "Name does not match" },
    { "Введіть ім’я профілю для підтвердження", "Enter the profile name to confirm" },
    { "Ви втратите доступ до збережень цього профілю. Цю дію не можна скасувати.", "You will lose access to this user's save data. This cannot be undone." },
    { "Видалити профіль", "Delete user" }, { "Не вдалося видалити профіль", "Could not delete user" },
    { "Підключити", "Connect" }, { "Відключити", "Disconnect" }, { "Підключення…", "Connecting…" },
    { "Знайти пристрій", "Pair device" }, { "Зупинити пошук", "Stop searching" },
    { "Не вдалося змінити підключення", "Could not change the connection" }, { "Не вдалося почати пошук", "Could not start searching" },
    { "Увімкніть режим сполучення на навушниках.", "Put your headphones in pairing mode." },
    { "Забути пристрій", "Forget device" }, { "Збережено", "Paired" }, { "Недоступно", "Unavailable" },
    { "Вільно / усього", "Free / total" }, { "Пам’ять", "Storage" },
    { "Дата й час", "Date and time" }, { "Часовий пояс", "Time zone" }, { "РРРР-ММ-ДД ГГ:ХХ", "YYYY-MM-DD HH:MM" },
    { "Синхронізація через інтернет", "Synchronize via internet" }, { "Не вдалося змінити час", "Could not set the date or time" },
    { "Звук", "Sound" }, { "Моно", "Mono" }, { "Стерео", "Stereo" }, { "Об’ємний", "Surround" },
    { "Телевізор", "TV" }, { "Діапазон RGB", "RGB range" }, { "Роздільна здатність", "Resolution" },
    { "Повний", "Full" }, { "Обмежений", "Limited" }, { "Авто", "Auto" },
    { "Не вдалося змінити налаштування телевізора", "Could not change TV settings" },
    { "Картридж", "Game card" }, { "Картридж вийнято", "Game card removed" }, { "Картридж вставлено", "Game card inserted" },
    { "Не вдалося прочитати картридж", "Could not read the game card" },
    { "Не вдалося очистити історію", "Could not clear history" }, { "Очистити", "Clear" },
    { "Очистити історію", "Clear history" }, { "Очистити історію?", "Clear history?" },
    // кольори, фони
    { "Синій", "Blue" }, { "Бірюзовий", "Teal" }, { "Бурштин", "Amber" }, { "Корал", "Coral" }, { "Білий", "White" }, { "Від гри", "From game" }, { "Червоний", "Red" }, { "Коли на консолі один профіль", "When the console has one profile" },
    { "Для ігор і системних вікон, після перезавантаження", "For games and system windows, after a restart" }, { "Може заважати бездротовим контролерам", "May interfere with wireless controllers" },
    { "Там є всі системні налаштування; повернення — програмою Onyx Shell у hbmenu", "It has all system settings; come back with the Onyx Shell app in hbmenu" }, { "Рожевий", "Pink" }, { "Топографія", "Topography" }, { "Обкладинка гри", "Game cover" },
    { "Завеликий", "Too big" }, { "Пошкоджений", "Damaged" }, { "Завеликий для меню: %d × %d", "Too big for the menu: %d × %d" }, { "Завеликий для меню: %d × %d, %d МБ", "Too big for the menu: %d × %d, %d MB" }, { "Не вдалося прочитати файл", "Could not read the file" },
    { "Чорний", "Black" }, { "Темно-сірий", "Dark gray" }, { "Контури", "Contours" }, { "Хвилі", "Waves" },
    // час
    { "1 хв", "1 min" }, { "3 хв", "3 min" }, { "5 хв", "5 min" }, { "10 хв", "10 min" }, { "30 хв", "30 min" }, { "Ніколи", "Never" },
    { "1 год", "1 hour" }, { "2 год", "2 hours" }, { "3 год", "3 hours" }, { "6 год", "6 hours" }, { "12 год", "12 hours" },
    // док
    { "Альбом", "Album" }, { "Контролери", "Controllers" }, { "Налаштування", "Settings" },
    // статус і сповіщення
    { "Зарядку під'єднано · %d%%", "Charger connected · %d%%" }, { "Зарядку від'єднано", "Charger disconnected" },
    { "Низький заряд: %d%%. Під'єднай зарядку", "Low battery: %d%%. Connect the charger" },
    { "Контролер під'єднано", "Controller connected" }, { "Контролер від'єднано", "Controller disconnected" },
    { "SD-карту вийнято", "SD card removed" }, { "Консоль у доку", "Docked" }, { "Консоль знято з дока", "Undocked" },
    // ігри
    { "гру", "the game" }, { "Гравець", "Player" },
    { "Закрити «%s»?", "Close “%s”?" },
    { "Скасувати", "Cancel" }, { "Закрити", "Close" },
    { "Не вдалося запустити «%s»", "Couldn't start “%s”" },
    { "«%s» завершилась з помилкою", "“%s” closed with an error" },
    { "Зрозуміло", "Got it" },
    { "Продовжити", "Resume" }, { "Запустити", "Start" },
    { "Видалити", "Delete" }, { "Видалити «%s»?", "Delete “%s”?" },
    { "Не вдалося видалити «%s»", "Couldn't delete “%s”" }, { "«%s» видалено", "“%s” deleted" },
    { "Назва гри", "Game title" }, { "Нічого не знайдено за «%s»", "Nothing found for “%s”" },
    // живлення, профілі
    { "Перезавантажити", "Restart" }, { "Вимкнути", "Power off" },
    { "Хто грає?", "Who's playing?" },
    { "Профіль: %s", "Profile: %s" },
    // hbmenu і Альбом
    // швидкі налаштування
    { "Сповіщення", "Notifications" }, { "Сповіщень немає", "No notifications" },
    { "Прошивка", "Firmware" }, { "SD-карта", "SD card" }, { "Пам'ять консолі", "System memory" },
    // HOME-меню
    { "Перезавантажити консоль?", "Restart the console?" },
    { "Розмір екрана", "Screen size" }, { "Зменште, якщо краї зображення обрізано", "Lower it if the picture edges are cut off" },
    { "Узгоджувати живлення з ТВ", "Match TV power state" }, { "Телевізор вмикається разом із консоллю", "The TV turns on with the console" },
    { "Вимикати звук без навушників", "Mute when headphones are removed" }, { "Коли їх від'єднано, динамік не вмикається сам", "The speaker stays silent after unplugging" },
    { "Не вдалося змінити налаштування", "Could not change the setting" },
    { "Консоль перезавантажиться", "The console will restart" },
    { "Завантаження %s", "Downloading %s" }, { "Перезавантаження…", "Restarting…" }, { "Не вдалося завантажити", "Download failed" },
    { "Не вдалося встановити оновлення", "Could not install the update" },
    { "Консоль перезавантажиться. Запущену гру буде закрито.", "The console will restart. The running game will be closed." },
    { "Оновлення оболонки", "Shell update" }, { "Встановлено останню версію", "You have the latest version" }, { "Що нового в %s", "What's new in %s" },
    { "перевірено сьогодні о %s", "checked today at %s" }, { "перевірено вчора о %s", "checked yesterday at %s" }, { "перевірено %s", "checked %s" },
    { "зараз %s", "now %s" }, { "Встановити оновлення?", "Install the update?" },
    { "Є оновлення", "Update available" }, { "Пізніше", "Later" }, { "Оновити", "Update" },
    { "Перевірити оновлення", "Check for updates" }, { "Перевірка…", "Checking…" },
    { "Найновіша версія", "Up to date" }, { "Не вдалося перевірити", "Check failed" }, { "Сама — раз на добу, коли є інтернет", "Automatically once a day when online" },
    { "Екран блокування", "Lock screen" }, { "Після ввімкнення і сну", "After power-on and sleep" },
    { "Перезавантажити в оригінальне меню?", "Restart to the original menu?" }, { "Повернути Onyx Shell?", "Bring back Onyx Shell?" },
    { "Не вдалося змінити HOME-меню: файл на SD-карті недоступний", "Couldn't switch the HOME menu: the file on the SD card isn't accessible" },
    { "HOME-меню", "HOME menu" }, { "Після перезавантаження", "After restart" }, { "оригінальне меню", "original menu" },
    { "Перезавантажити в оригінальне меню", "Restart to the original menu" }, { "Повернути Onyx Shell", "Bring back Onyx Shell" },
    { "Зараз вимкнено: після перезавантаження стартує стандартне меню.", "Currently off: the standard menu starts after a restart." },
    // налаштування: оболонка
    { "Оболонка", "Shell" }, { "Мова оболонки", "Shell language" },
    { "Для розробників", "Developer options" }, { "Режим розробника", "Developer mode" },
    { "Збірка", "Build" }, { "Режим розробника · %d/7", "Developer mode · %d/7" },
    { "Режим розробника ввімкнено", "Developer mode enabled" },
    { "Режим розробника вимкнено", "Developer mode disabled" },
    { "Режим розробника вже ввімкнено", "Developer mode is already enabled" },
    { "Сполучити ПК", "Pair PC" }, { "Забути ПК", "Forget PC" },
    { "Керувати з ПК без підтверджень", "Control from PC without confirmation" },
    { "Файли на SD-карті, встановлення збірок і перезавантаження", "SD card files, build installs and restarts" },
    { "ПК підключено", "PC paired" },
    { "Не вдалося запустити Onyx Bridge", "Could not start Onyx Bridge" },
    { "Застосувати збірку з ПК?", "Apply build from PC?" },
    { "Не вдалося оновити оболонку", "Could not update the shell" },
    { "Замінити збереження резервною копією?", "Replace this save with the backup?" },
    { "Створити резервну копію збереження?", "Back up this save?" },
    { "Обробка збереження…", "Processing save…" }, { "Помилка збереження", "Save operation failed" },
    { "Збереження оброблено", "Save operation completed" },
    { "Підтвердити", "Confirm" }, { "Увімкнути", "Enable" },
    { "Нижня панель", "Dock" },
    { "Колір акценту", "Accent color" }, { "Різнокольорова рамка", "Multicolor outline" },
    { "Експортувати налаштування", "Export settings" },
    { "Файл: sd:/config/onyxshell/settings.onyx. На іншій консолі поклади його туди ж — застосується сам",
      "File: sd:/config/onyxshell/settings.onyx. Put it in the same folder on another console and it applies itself" }, { "Налаштування збережено у файл", "Settings saved to a file" },
    { "Налаштування застосовано з файлу", "Settings applied from a file" }, { "Не вдалося застосувати файл налаштувань", "Could not apply the settings file" },
    { "Не вдалося записати на SD-карту", "Could not write to the SD card" }, { "Фон", "Background" }, { "Затемнення фону", "Background dimming" },
    // вибір фону
    { "Знімок", "Screenshot" }, { "З Альбому", "From Album" }, { "Зробити фоном", "Set as background" },
    { "Видалити фон?", "Delete this background?" }, { "Не вдалося видалити файл", "Couldn't delete the file" },
    { "Не вдалося взяти знімок з Альбому", "Couldn't read the screenshot from the Album" },
    { "Не вдалося записати фон на SD-карту", "Couldn't save the background to the SD card" },
    { "В Альбомі немає знімків", "No screenshots in the Album" }, { "Свої фони", "Your own backgrounds" },
    { "Анімований WebP оживає прямо на головній", "Animated WebP comes alive right on Home" },
    { "Не вдалося створити профіль", "Could not create the profile" },
    { "{d} {m}", "{m} {d}" },
    { "Останнє відкрите — першим", "Last opened goes first" }, { "Гра чи homebrew в «Усіх іграх», за будь-якого порядку", "A game or homebrew in “All games”, in any sort order" },
    { "Кнопка Kefir Hub", "Kefir Hub button" }, { "Кольоровий значок", "Color icon" }, { "Літера «К»", "Letter K" }, { "У нижньому рядку головного екрана", "In the bottom row of the home screen" },
    { "Запущена програма", "Running app" }, { "Велика плитка", "Large tile" }, { "Значок біля профілю", "Icon next to the profile" },
    { "Плитка стоїть першою в «Усіх іграх»", "The tile comes first in All games" },
    { "Вібрація при навігації", "Vibration on navigation" }, { "Звуки інтерфейсу", "Interface sounds" },
    { "Вкладка «Музика» у швидкому меню", "Music tab in the quick menu" }, { "Вкладка «Bluetooth» у швидкому меню", "Bluetooth tab in the quick menu" },
    { "Меню, що відкривається довгим утриманням HOME", "The menu opened by holding HOME" },
    // налаштування: інтернет
    { "Інтернет", "Internet" },
    { "Налаштування мережі", "Network settings" },
    { "Не вдалося змінити стан Wi-Fi", "Couldn't change Wi-Fi status" },
    { "Не вдалося відкрити вікно підключення", "Couldn't open the connection window" },
    { "Мережа", "Network" }, { "Не підключено", "Not connected" }, { "IP-адреса", "IP address" }, { "MAC-адреса", "MAC address" },
    { "Дротова мережа", "Wired network" },
    // налаштування: профілі, контролери, amiibo
    { "Профілі", "Profiles" },
    { "Змінити", "Change" }, { "Змінити ім'я", "Change name" }, { "Змінити аватар", "Change avatar" }, { "Додати профіль", "Add profile" },
    { "Оновити контролери", "Update controllers" },
    { "Кожен пункт відкриває стандартне вікно: прикладіть amiibo до правого стіка.", "Each item opens the standard window: hold the amiibo to the right stick." },
    { "Власник і ім'я", "Owner and nickname" }, { "Видалити дані гри", "Delete game data" }, { "Відновити дані", "Restore data" }, { "Скинути amiibo", "Reset amiibo" },
    // налаштування: сон, система
    { "Сон", "Sleep" }, { "Автосон у руках", "Auto-sleep in handheld" }, { "Автосон на телевізорі", "Auto-sleep on TV" },
    { "Засинати під час відео", "Sleep while playing video" }, { "Прокидатися, коли під'єднано живлення", "Wake when power is connected" },
    { "Система", "System" }, { "Розгін", "Overclock" }, { "Частоти — в оверлеї sys-clk", "Set clocks in the sys-clk overlay" }, { "Вимкнено в Kefir Hub", "Turned off in Kefir Hub" },
    { "Ім'я консолі", "Console name" }, { "Ім'я консолі: %s", "Console name: %s" }, { "Мова", "Language" }, { "Мова системи", "System language" },
    { "Японська", "Japanese" }, { "Англійська (США)", "English (US)" }, { "Французька", "French" }, { "Німецька", "German" },
    { "Італійська", "Italian" }, { "Іспанська", "Spanish" }, { "Китайська (спрощена)", "Chinese (Simplified)" }, { "Корейська", "Korean" },
    { "Нідерландська", "Dutch" }, { "Португальська", "Portuguese" }, { "Російська", "Russian" }, { "Китайська (традиційна)", "Chinese (Traditional)" },
    { "Англійська (Британія)", "English (UK)" }, { "Французька (Канада)", "French (Canada)" }, { "Іспанська (Латинська Америка)", "Spanish (Latin America)" },
    { "Португальська (Бразилія)", "Portuguese (Brazil)" },
    { "Зберігати знімки", "Save screenshots to" }, { "USB 3.0 у доку", "USB 3.0 in dock" }, { "Автооновлення ігор", "Auto-update games" },
    { "Автозавантаження куплених ігор", "Auto-download purchased games" }, { "Надсилати дані про консоль", "Send console data" },
    { "Регіон", "Region" }, { "Серійний номер", "Serial number" },
    { "Японія", "Japan" }, { "Америка", "Americas" }, { "Європа", "Europe" }, { "Австралія", "Australia" },
    { "Гонконг / Тайвань / Корея", "Hong Kong / Taiwan / Korea" }, { "Китай", "China" },
    // підказки внизу
    { "Скинути пошук", "Clear search" }, { "Опції", "Options" }, { "Назад", "Back" }, { "Відкрити", "Open" },
    { "Змінити профіль", "Change profile" }, { "Вибрати", "Select" },
    // екран блокування
    { "Натисни тричі", "Press three times" },
    { "Закрити гру й запустити іншу?", "Close the game and start another?" }, { "Ні", "No" },
    { "Видалити програму", "Delete app" }, { "Інші файли залишаться на SD-карті.", "Other files will stay on the SD card." },
    { "Закрити гру?", "Close the game?" }, { "Видалити гру", "Delete game" },
    { "Щоб грати знову, її доведеться встановити заново.", "To play again, you'll have to reinstall it." },
    { "Утримуй %s", "Hold %s" },
    { "і відкрий Альбом ще раз: без %s він відкриває hbmenu.", "and open the Album again: without %s it opens hbmenu." },
    { "Щоб повернути Onyx Shell, відкрий у hbmenu програму Onyx Shell і натисни A.", "To bring Onyx Shell back, open the Onyx Shell app in hbmenu and press A." }, { "Запущену гру буде закрито.", "The running game will be closed." },
    { "У Hekate знову вибери Atmosphère.", "In Hekate, choose Atmosphère again." },
    // швидкі налаштування, живлення, дрібне (раніше лишалися українською)
    { "Підключено", "Connected" },
    { "Вимкнення…", "Shutting down…" },
    { "Не вдалося записати запит на SD-карту", "Couldn't write the request to the SD card" },
    { "Додати", "Add" }, { "Пропускати вибір користувача", "Skip user selection" },
    // бібліотека
    { "Як аплет", "As applet" }, { "Onyx Box недоступний. Виберіть «Як аплет».", "Onyx Box unavailable. Choose As applet." },
    // дата словами (dates.hpp)
    { "Неділя", "Sunday" }, { "Понеділок", "Monday" }, { "Вівторок", "Tuesday" }, { "Середа", "Wednesday" },
    { "Четвер", "Thursday" }, { "П'ятниця", "Friday" }, { "Субота", "Saturday" }, { "січня", "January" },
    { "лютого", "February" }, { "березня", "March" }, { "квітня", "April" }, { "травня", "May" },
    { "червня", "June" }, { "липня", "July" }, { "серпня", "August" }, { "вересня", "September" },
    { "жовтня", "October" }, { "листопада", "November" }, { "грудня", "December" }, { "{w}, {d} {m}", "{w}, {m} {d}" },
    // перевірка контролера й екрана, калібрування стіків
    { "Перевірка кнопок і стіків", "Test buttons and sticks" }, { "Перевірка екрана", "Test the touchscreen" }, { "Перевірено: %d%%", "Tested: %d%%" }, { "Працює весь екран", "The whole screen works" }, { "Перевірена кнопка має зелену рамку. Стік теж натискається.", "A tested button gets a green outline. The sticks can be pressed too." },
    { "Проведіть пальцем по всьому екрану: незафарбоване місце не відчуває дотику.", "Slide a finger over the whole screen: an unpainted spot does not feel touch." },
    { "Кнопку HOME і кнопку знімка тут перевірити не можна.", "The HOME and Capture buttons cannot be tested here." }, { "Утримуйте, щоб вийти", "Hold to exit" },
    { "Калібрування стіків", "Stick calibration" }, { "Скинути калібрування стіка", "Reset stick calibration" },
    { "Кнопки SL і SR працюють, коли Joy-Con від'єднано від консолі.", "The SL and SR buttons work when the Joy-Con is detached from the console." },
    { "Геймпад", "Gamepad" }, { "лівий стік", "left stick" }, { "правий стік", "right stick" }, { "Під'єднайте контролер", "Connect a controller" },
    { "Не вдалося калібрувати стік", "Could not calibrate the stick" }, { "Відхиліть стік до упору в бік стрілки й тримайте", "Tilt the stick fully toward the arrow and hold it" },
    { "Зробіть декілька повних кіл по самому краю й відпустіть стік", "Make several full circles along the edge, then release the stick" }, { "Є! Тепер відпустіть стік", "Done! Now release the stick" },
    { "Не зараховано, повторіть", "Not accepted, try again" }, { "Спершу відкалібруйте інший стік", "Calibrate the other stick first" },
    { "Зберігаю калібрування…", "Saving the calibration…" }, { "Калібрування збережено", "Calibration saved" }, { "Повернуто заводське калібрування", "Factory calibration restored" },
    { "Чутливість екрана", "Touchscreen sensitivity" }, { "Стилус", "Stylus" }, { "Стандартна", "Standard" },
    // акумулятор
    { "Акумулятор", "Battery" }, { "Заряд", "Charge" }, { "Живлення", "Power supply" }, { "До розрядження", "Time to empty" }, { "Стан акумулятора", "Battery health" },
    { "Залишок", "Remaining" }, { "Повна місткість", "Full capacity" }, { "Заводська місткість", "Design capacity" }, { "Цикли зарядки", "Charge cycles" },
    { "Струм", "Current" }, { "Плюс — заряджається, мінус — розряджається", "Plus: charging, minus: discharging" }, { "Напруга", "Voltage" }, { "Температура", "Temperature" },
    { "Не під'єднано", "Not connected" }, { "Звичайна зарядка", "Standard charger" }, { "Слабка зарядка", "Low-power charger" }, { "Несумісна зарядка", "Unsupported charger" },
    { "%.0f мА·год", "%.0f mAh" }, { "%+.0f мА", "%+.0f mA" }, { "%.2f В", "%.2f V" },
};

#include "i18n_data.inc"                                 // TR: усі мови, рядки в порядку EN (tools/i18n.py)
constexpr int ROWS = sizeof EN / sizeof *EN;
static_assert(ROWS == TR_ROWS, "tools/i18n.py прочитав не всі рядки таблиці EN");
static_assert(sizeof TR / sizeof *TR == langs::COUNT, "langs.hpp і i18n_data.inc розійшлися");
static const char* text[ROWS];                          // рядки поточної мови

static const std::unordered_map<std::string_view, int>& table() {
    static const std::unordered_map<std::string_view, int> m = [] {
        std::unordered_map<std::string_view, int> t;
        for (int i = 0; i < ROWS; i++) t.emplace(EN[i][0], i);
        return t;
    }();
    return m;
}

void set(int lang) {
    lang = langs::clamp(lang);
    langs::load(lang, false, EN, TR, text, ROWS);
    cur = lang;
}
int get() { return cur; }

const char* tr(const char* uk) {
    if (!uk || !text[0]) return uk;                      // мову ще не задано
    auto& t = table();
    auto it = t.find(uk);
    return it == t.end() ? uk : text[it->second];
}

std::string fmt(const char* uk, ...) {
    char buf[512];
    va_list ap; va_start(ap, uk);
    vsnprintf(buf, sizeof buf, tr(uk), ap);
    va_end(ap);
    return buf;
}

const char* name(int lang) { return langs::ALL[langs::clamp(lang)].name; }

} // namespace i18n
