#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace bridge {
using Bytes = std::vector<uint8_t>;
// Збірка з ПК (ядро з меню й ресурси): записана поруч, стає на місця лише після згоди на консолі, діє після перезавантаження
bool updatePending();                // попередня ще чекає на перезавантаження
bool applyBuild();
void dropBuild();
bool start();
void stop();
bool active();
bool paired();
void beginPair();
std::string pairCode();
bool pairing();
bool pairedNow();
void cancelPair();
void forget();
void allow(bool value);
void trust(bool value);              // без згоди на консолі: файли на SD (вмикають лише на самій консолі)
std::string take();
uint64_t approvalId();
void resolve(uint64_t id, const std::string& text, bool ok);
void reply(const std::string& text, bool ok = true);
void screenshot(Bytes pixels);
}
