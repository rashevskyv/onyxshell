#pragma once
#include <string>
#include <vector>

namespace update {
enum State { Idle, Checking, Latest, Available, Failed, Downloading, Ready, DownloadFailed, Installed };
void start();                // раз на добу перевірити останній реліз на GitHub; новіша версія завантажується у фоні
void checkNow();             // перевірити зараз (пункт у налаштуваннях)
State status();              // стан останньої перевірки за цей запуск
int progress();              // завантаження, відсотки
void stop();                 // перед виходом інтерфейсу: дочекатися фонової роботи (завантаження обривається)
void pause();                // перед сном: обірвати перевірку чи завантаження — мережа меню на час сну закрита
void resume();               // меню знову на екрані: продовжити те, що обірвав pause, або перевірити, якщо минула доба
std::string available();     // версія новіша за поточну або порожньо
std::string readyVersion();  // завантажена й звірена версія, що чекає на встановлення, або порожньо
struct News { std::string version; std::vector<std::string> lines; };
News news(const char* lang); // що нового в останньому відомому релізі; немає цією мовою — англійською
long checked();              // коли востаннє відповів GitHub (час UTC), 0 — ще ніколи
bool install();              // поставити завантажені файли на місця; далі — перезавантаження
}
