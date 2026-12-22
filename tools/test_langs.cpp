// Перевірка правок перекладу з картки (source/langs.hpp): g++ -std=c++20 tools/test_langs.cpp -o /tmp/test_langs && /tmp/test_langs
#undef NDEBUG
#include <cassert>
#include "../source/langs.hpp"

int main() {
    static const char* const EN[][2] = { { "Так", "Yes" }, { "Гра %s, %d%%", "Game %s, %d%%" }, { "Назад", "Back" }, { "Звук", "Sound" } };
    const char* out[4];
    auto run = [&](const char* json, bool overlay) {
        for (int i = 0; i < 4; i++) out[i] = EN[i][1];
        static std::string b; b = json;
        langs::apply(b.data(), overlay, EN, out, 4);
    };
    auto is = [&](int i, const char* s) { return !strcmp(out[i], s); };
    const char* all = "\xEF\xBB\xBF{ \"overlay\": { \"Назад\": \"O\" }, \"menu\": { \"Так\": \"A, {\\\"b\\\"}\\n\\u0457\\ud83d\\ude00\", \"Гра %s, %d%%\": \"%d %s\", \"Назад\": \"M\", \"Немає\": \"x\", \"Звук\": \"\" } }";
    run(all, true);  assert(is(0, "A, {\"b\"}\n\u0457\U0001F600") && is(1, "Game %s, %d%%") && is(2, "O") && is(3, "Sound"));
    run(all, false); assert(is(2, "M"));
    run("{\"menu\":{\"Гра %s, %d%%\":\"%s: %d%%\",\"Так\":5,\"Назад\":\"N\"}}", false); assert(is(1, "%s: %d%%") && is(0, "Yes") && is(2, "N"));
    for (std::string s = all; !s.empty(); s.pop_back()) run(s.c_str(), true);      // обірваний у будь-якому місці файл не шкодить
    assert(langs::sameFormat("100 %", "100 %") && !langs::sameFormat("a", "a %n") && !langs::sameFormat("%s", "%d"));
    puts("ok");
}
