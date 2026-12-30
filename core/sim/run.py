"""Модель консолі навколо справжнього коду ядра: сон, HOME, блокування й запуск ігор у випадковому порядку.
Ловить чорний екран, обхід блокування і сон, коли за меню призупинена гра (його система не переживає).
Запуск: python core/sim/run.py [скільки випадкових сценаріїв, стандартно 1000]; потрібні Visual Studio Build Tools."""
import io, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = tempfile.mkdtemp(prefix="onyxcore-sim-")
VCVARS = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
sys.stdout.reconfigure(encoding="utf-8")
for f in ("switch.h", "sim.cpp", "scen.inc"):
    shutil.copy(os.path.join(HERE, f), OUT)

# Ядро як є, без того, чого на ПК немає: служб, SD-карти, onyxloader
s=io.open(ROOT+'/core/source/core_main.cpp',encoding='utf-8').read().replace('\r\n','\n')
i=s.index('extern "C" {'); j=s.index('static const char* kGuard'); s=s[:i]+s[j:]
def stub(sig,body):
    global s
    i=s.index(sig); k=s.index('{',s.index(')',i)); d=0; e=k
    while True:
        if s[e]=='{': d+=1
        if s[e]=='}':
            d-=1
            if d==0: break
        e+=1
    s=s[:k]+body+s[e+1:]
stub('static void log(const char* fmt','{ va_list ap; va_start(ap,fmt); simLog(fmt,ap); va_end(ap); }')
stub('static void ensureSave(','{}'); stub('static void prepareGame(','{}'); stub('static void bootGuard(','{}')
stub('static bool loadLoaderNsp(','{ return false; }'); stub('static void ecsServe(','{}'); stub('static bool loaderBegin(','{ return false; }'); stub('static void loaderEnd(','{}')
stub('static void logMemory(','{}')
stub('static void cacheMenuSounds(','{}'); stub('static void startWatchdog(','{}'); stub('static void raisePriority(','{}'); stub('static void dogLoop(','{}'); stub('static void applyUiUpdate(','{}')
s=re.sub(r'alignas\(16\) static u8 g_ecsPtrBuf[^\n]*\n','',s)
s=s.replace('#include <unistd.h>','').replace('#include "../../source/logfile.hpp"','').replace('#include "../../source/lock_card.hpp"','#include "lock_card.hpp"').replace('rotateLog("shell"); rotateLog("loader");','').replace('#include "../../source/homeswitch.h"','').replace('homeswSet(0);','')
s=s.replace('int main(int, char**)','int coreMain()')
io.open(OUT+'/core_gen.inc','w',encoding='utf-8').write('#line 1 "core_gen.inc"\n'+s)
p=io.open(ROOT+'/source/homeipc.hpp',encoding='utf-8').read(); io.open(OUT+'/homeipc.hpp','w',encoding='utf-8').write(p)
p=io.open(ROOT+'/source/uiport.hpp',encoding='utf-8').read(); io.open(OUT+'/uiport.hpp','w',encoding='utf-8').write(p)
p=io.open(ROOT+'/source/ports.hpp',encoding='utf-8').read(); io.open(OUT+'/ports.hpp','w',encoding='utf-8').write(p)
p=io.open(ROOT+'/source/lock_card.hpp',encoding='utf-8').read(); io.open(OUT+'/lock_card.hpp','w',encoding='utf-8').write(p)

b = subprocess.run(f'call "{VCVARS}" >nul && cl /nologo /std:c++20 /O2 /EHsc /utf-8 /W0 /D_CRT_SECURE_NO_WARNINGS /I. sim.cpp',
                   shell=True, cwd=OUT, capture_output=True, text=True, errors="replace")
EXE = os.path.join(OUT, "sim.exe")
if not os.path.exists(EXE):
    sys.exit("модель не зібралась:\n" + b.stdout[-3000:])


def play(*a):
    return subprocess.run([EXE, *a], capture_output=True).stdout.decode("utf-8", "replace").strip()


bad = 0
for s in ("home_routes", "game_sleep", "menu_sleep", "menu_sleep_twice", "lock_mash", "menu_no_game", "launch_request"):
    o = play(s)
    print(o if "ПОМИЛКА" in o else o.splitlines()[0])
    bad += "ПОМИЛКА" in o
n, why = int(sys.argv[1]) if len(sys.argv) > 1 else 1000, {}
for i in range(n):
    o = play("rand", str(i))
    if "ПОМИЛКА" in o:
        why.setdefault(o.split("ПОМИЛКА: ")[1].split(" (снів")[0], []).append((i, o))
for k, v in why.items():
    print(f"\n{k}: {len(v)} з {n}, номери {[x[0] for x in v[:8]]}\n" + "\n".join(v[0][1].splitlines()[-30:]))
print(f"\nвипадкових {n}, з помилками {sum(map(len, why.values()))}")
shutil.rmtree(OUT, ignore_errors=True)
sys.exit(1 if bad else 0)
