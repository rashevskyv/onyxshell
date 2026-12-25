#!/usr/bin/env python3
"""Переклади оболонки: i18n/<код>.json -> source/i18n_data.inc і overlay/source/i18n_data.inc (збірка викликає сама).

python tools/i18n.py              створити .inc
python tools/i18n.py check        звірити переклади: усі рядки є, printf-шаблони ті самі, літери є у шрифті Onest
python tools/i18n.py check width  ще й показати рядки, помітно ширші за український та англійський (для коротких підписів)
python tools/i18n.py todo <код>   чого бракує в мові (JSON: ключ -> англійський)

Ключ — український рядок з коду, його не міняти; правити лише значення після двокрапки (і в uk.json теж).
Той самий файл працює й без збірки: на SD-картці це config/onyxshell/i18n/<код>.json (див. langs.hpp). Розділ "menu" — рядки з source/i18n.cpp; "overlay" — рядки onyxoverlay, яких у меню немає
або які там перекладено інакше.
"""
import json, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIT = r'"((?:[^"\\]|\\.)*)"'
CJK = ("ja", "ko", "zh", "zhtw")


def read(p):
    with open(os.path.join(ROOT, p), encoding="utf-8") as f:
        return f.read()


def table(path):
    """Рядки таблиці EN у файлі: [(український, англійський)]"""
    s = read(path)
    s = s[s.index("EN[][2] = {"):]
    return [(json.loads(f'"{a}"'), json.loads(f'"{b}"')) for a, b in re.findall(r"\{\s*" + LIT + r",\s*" + LIT + r"\s*\}", s[:s.index("\n    };") if "\n    };" in s else s.index("\n};")])]


def langs():
    return re.findall(r'\{ "(\w+)", "', read("source/langs.hpp"))


def load(code):
    p = os.path.join(ROOT, "i18n", code + ".json")
    return json.load(open(p, encoding="utf-8")) if os.path.exists(p) else {}


def tables():
    menu, ovl = table("source/i18n.cpp"), table("overlay/source/main.cpp")
    en = dict(menu)
    own = [(k, v) for k, v in ovl if en.get(k) != v]
    return menu, ovl, own


def generate():
    menu, ovl, _ = tables()
    data = [(c, load(c)) for c in langs()]
    for rows, path, section in ((menu, "source/i18n_data.inc", "menu"), (ovl, "overlay/source/i18n_data.inc", "overlay")):
        out = [f"// Створено tools/i18n.py з i18n/*.json — руками не міняти\nstatic constexpr int TR_ROWS = {len(rows)};\nstatic const char* const TR[] = {{\n"]
        for code, d in data:
            out.append(f"// {code}\n")
            m, o = d.get("menu", {}), d.get("overlay", {})
            for k, en in rows:
                v = m.get(k, "") if section == "menu" else o.get(k) or m.get(k, "")
                if v == (k if code == "uk" else en): v = ""            # такий самий рядок уже є в таблиці EN
                out.append('"' + v.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '\\0"\n')
            out.append(",\n")
        text = "".join(out) + "};\n"
        full = os.path.join(ROOT, path)
        if not os.path.exists(full) or open(full, encoding="utf-8").read() != text:
            with open(full, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)


def advances():
    """Ширини літер Onest Medium в em: {код: ширина}. Без fontTools: cmap (формат 4 чи 12), hhea, hmtx, head."""
    import struct
    b = open(os.path.join(ROOT, "romfs/fonts/Onest-Medium.ttf"), "rb").read()
    t = {b[12 + 16 * i:16 + 16 * i].decode(): struct.unpack(">I", b[20 + 16 * i:24 + 16 * i])[0] for i in range(struct.unpack(">H", b[4:6])[0])}
    em = struct.unpack(">H", b[t["head"] + 18:t["head"] + 20])[0]
    nh = struct.unpack(">H", b[t["hhea"] + 34:t["hhea"] + 36])[0]
    adv = lambda g: struct.unpack(">H", b[t["hmtx"] + 4 * min(g, nh - 1):][:2])[0] / em
    c, out = t["cmap"], {}
    for i in range(struct.unpack(">H", b[c + 2:c + 4])[0]):
        s = c + struct.unpack(">I", b[c + 8 + 8 * i:c + 12 + 8 * i])[0]
        if struct.unpack(">H", b[s:s + 2])[0] != 4:
            continue
        n = struct.unpack(">H", b[s + 6:s + 8])[0] // 2
        u = lambda at: struct.unpack(">H", b[at:at + 2])[0]
        for k in range(n):
            end, start = u(s + 14 + 2 * k), u(s + 16 + 2 * n + 2 * k)
            delta, at = u(s + 16 + 4 * n + 2 * k), s + 16 + 6 * n + 2 * k
            for cp in range(start, min(end, 0xFFFE) + 1):
                g = u(at + u(at) + 2 * (cp - start)) if u(at) else cp
                if g and (g := (g + delta) & 0xFFFF):
                    out[cp] = adv(g)
    return out


# Місця, де рядок не обрізається і не переноситься: ключі разом мають бути не ширші за стільки em
FIT = [("overlay", ("Панель", "Музика"), 7.4),          # вкладки швидкого меню поруч із годинником
       ("menu", ("Розкладка",), 8.7), ("menu", ("Розмір плиток",), 8.7)]   # стовпчик підписів у вікні вигляду вкладки, 148 px


def check(width):
    menu, _, own = tables()
    adv, bad = advances(), 0
    size = lambda s: sum(adv.get(ord(ch), 1.0) for ch in s)
    spec = lambda s: re.findall(r"%[-+0-9.]*(?:l{0,2})[a-zA-Z%]|\{[wdm]\}", s)
    for code in langs():
        d = load(code)
        for section, rows in (("menu", menu), ("overlay", own)):
            tr = d.get(section, {})
            say = lambda k, why: print(f"{code} {section}: {why}: {k!r} -> {tr.get(k)!r}")
            for k in tr.keys() - dict(rows).keys():
                say(k, "зайвий рядок"); bad += 1
            for k, en in rows:
                v = tr.get(k, "")
                errs = []
                if not v: errs.append("немає перекладу")
                elif "{d}" in k:                              # порядок у даті в кожної мови свій
                    if sorted(spec(v)) != sorted(spec(k)): errs.append("шаблон дати")
                elif spec(v) != spec(k): errs.append("інший printf-шаблон")
                if v and (v[0] == " ") != (en[0] == " "): errs.append("пробіл на початку")
                if v and v != v.rstrip(): errs.append("пробіл у кінці")
                miss = [ch for ch in v if ord(ch) not in adv]
                if code in CJK: miss = [ch for ch in miss if not (0x2E80 <= ord(ch) <= 0x9FFF or 0xAC00 <= ord(ch) <= 0xD7A3 or 0xFF00 <= ord(ch) <= 0xFFEF)]
                if miss: errs.append("немає у шрифті: " + "".join(miss))
                if code not in ("uk", "be") and re.search("[А-яЁёІіЇїЄєҐґ]", v.replace("«К»", "")): errs.append("кирилиця")
                if len(v.encode()) > 110 and "%" in k: errs.append("задовгий для буфера")
                for e in errs: say(k, e); bad += 1
                if width and v and len(en) < 34 and size(v) > 1.35 * max(size(k), size(en)) and size(v) > 7: say(k, f"ширина {size(v):.1f} проти {max(size(k), size(en)):.1f}")
        for section, keys, most in FIT:
            em = sum(size(d.get(section, {}).get(k, "")) for k in keys)
            if em > most: print(f"{code} {section}: не влазить, {em:.1f} em проти {most}: {keys}"); bad += 1
    print("Помилок:", bad)
    return bad


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    if cmd == "check":
        sys.exit(1 if check("width" in sys.argv) else 0)
    if cmd == "todo":
        menu, _, own = tables()
        d = load(sys.argv[2])
        print(json.dumps({s: {k: v for k, v in r if not d.get(s, {}).get(k)} for s, r in (("menu", menu), ("overlay", own))}, ensure_ascii=False, indent=1))
    else:
        generate()
