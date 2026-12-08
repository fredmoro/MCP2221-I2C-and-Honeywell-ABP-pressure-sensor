# Honeywell ABPLANT015PD2A5 + MCP2221 – mag DLL és tesztprogram

Windows C++17 projekt (CMake), két részből áll:

| Cél | Fájl | Leírás |
|---|---|---|
| **AbpMcp2221.dll** | `core/` | Mag könyvtár: MCP2221 USB-HID I2C master + Honeywell ABP adatfeldolgozás. C ABI, így C/C++/C#/Python projektekből is használható. |
| **AbpTest.exe** | `test/` | Konzolos tesztprogram: folyamatosan kiírja a nyomást **mbar**-ban (és a hőmérsékletet). |

Külső függőség nincs: a DLL közvetlenül a Windows HID API-t (`hid.lib`, `setupapi.lib`) használja, a Microchip DLL-re nincs szükség. Statikus CRT-vel fordul, ezért a VC++ redistributable sem kell a célgépen.

## Szenzor (alapbeállítások)

`ABP L AN T 015PD 2 A 5` →
- **015PD**: ±15 psi differenciális (±1034,2 mbar)
- **2**: I2C, cím **0x28**
- **A**: átviteli függvény 10–90 % (1638 … 14745 count, 14 bit)
- **5**: 5,0 V táp

Átszámítás: `P[psi] = (count − 1638) · 30 / (14745 − 1638) − 15`, `P[mbar] = P[psi] · 68,9476`.
Más ABP típushoz csak az `AbpConfig` mezőit kell átírni (`pmin_psi`, `pmax_psi`, `i2c_address`, `output_min/max_counts`).

## Fordítás

**Visual Studio 2022:** *File → Open → Folder…* a projekt mappájára, a konfigurációnál válaszd az `x64-release` / `x64-debug` presetet, indítási elem: `AbpTest.exe`.

**VS Code:** a *CMake Tools* és *C/C++* bővítményekkel nyisd meg a mappát, válaszd a `Visual Studio 2022 x64` configure presetet, majd *Build*.

**Parancssor** (a VS-hez tartozó cmake-kel, ha a `cmake` nincs a PATH-on, „Developer PowerShell for VS 2022”-ből):

```powershell
cmake --preset vs2022-x64
```
```powershell
cmake --build --preset x64-release
```

Kimenet: `build\x64\bin\Release\AbpMcp2221.dll`, `AbpTest.exe`, az import lib: `build\x64\lib\Release\AbpMcp2221.lib`.
Terjeszthető csomag (`dist\x64\{bin,lib,include}`):

```powershell
cmake --install build\x64 --config Release
```

32 bites DLL kell (pl. régi 32 bites host alkalmazáshoz)? `vs2022-win32` / `win32-release` preset.

## Tesztprogram

```powershell
.\build\x64\bin\Release\AbpTest.exe
```

```
Opciók:
  -d, --device N     MCP2221 sorszáma (alap: 0)
  -a, --addr HEX     szenzor I2C címe (alap: 0x28)
  -s, --speed HZ     I2C sebesség 47000..400000 (alap: 100000)
  -i, --interval MS  mintavételi idő (alap: 500 ms)
  -n, --count N      N mérés után kilép (0 = végtelen)
  -z, --zero [N]     nullázás N minta átlagával (alap: 50)
  -o, --offset MBAR  korábban mért nullpont-offset beállítása
  -r, --raw          nyers count / státusz kiírása
  -l, --list         MCP2221 eszközök száma
      --scan         I2C busz feltérképezése (hibakereséshez)
```

Kimenet példa:

```
     1  21:50:12.345   P =     +0.412 mbar   T =   23.8 °C
```

Ctrl+C-re leáll, és kiírja a min/max/átlag értéket.

## Beemelés más projektbe

Szükséges: `core/include/abp_mcp2221.h` (+ opcionálisan `abp_mcp2221.hpp`), `AbpMcp2221.lib`, `AbpMcp2221.dll`.

**CMake-ből** (forrással együtt): `add_subdirectory(path/to/core)` és `target_link_libraries(app PRIVATE AbpMcp2221)`.

**C API:**

```c
AbpConfig cfg;
abp_default_config(&cfg);
AbpDevice* dev;
if (abp_open(&cfg, &dev) == ABP_OK) {
    AbpReading r;
    if (abp_read(dev, &r) >= 0)
        printf("%.3f mbar\n", r.pressure_mbar);
    abp_close(dev);
} else {
    printf("hiba: %s\n", abp_last_error());
}
```

**C++ wrapper** (kivételt dob hibánál):

```cpp
#include "abp_mcp2221.hpp"
abp::Sensor s;                 // alapbeállítás: ABPLANT015PD2A5, MCP2221 #0
double p = s.readMbar();
```

**Nullázás (tárázás):** a szenzor gyári nullpont-hibája ennél a méréshatárnál néhányszor 10 mbar is lehet (nálunk kb. +20 mbar) – ez a gyári tűrésen belül van, a gyakorlatban nullázni kell.

```c
double off;
abp_zero(dev, 50, &off);      /* mindkét csonk azonos nyomáson (pl. szabad levegő)! */
/* ... innentől az abp_read nullázott értéket ad: r.pressure_mbar */
abp_set_offset(dev, off);     /* elmentett offset visszaállítása későbbi indításkor */
```

C++-ból: `s.zero(50)`, `s.setOffset(x)`, `s.offset()`. Az `AbpReading.offset_mbar` mezőben látszik az alkalmazott offset; a korrigálatlan érték `pressure_mbar + offset_mbar`.
Az offset hőmérsékletfüggő, ezért célszerű minden mérés/indulás elején, pár másodperc bemelegedés után újranullázni. A meredekséghibát (span) a nullázás nem korrigálja.

**C# P/Invoke:** `[DllImport("AbpMcp2221.dll", CallingConvention = CallingConvention.Cdecl)]`, a struktúrák `LayoutKind.Sequential`.

Visszatérési kódok: `>= 0` siker (`ABP_WARN_STALE_DATA` = a szenzor az előző mintát adta vissza, túl gyors olvasás), `< 0` hiba – részletes szöveg: `abp_last_error()`. Egy handle szálbiztos; ugyanazt az MCP2221-et egyszerre csak egy handle használja.

## Bekötés, hibakeresés

- MCP2221 SDA/SCL → szenzor SDA/SCL, közös GND, szenzor táp **5 V** (a `…A5` változat 5 V-os!). A lábkiosztást az ABP adatlap SMT („L”) tokjánál nézd meg.
- I2C felhúzó ellenállások (pl. 4,7 kΩ) kellenek; sok MCP2221 modulon már rajta vannak.
- `I2C NACK` hiba → `AbpTest --scan`: ha 0 eszköz válaszol, de `SCL=1 SDA=1`, akkor a busz rendben van, csak a szenzor nem látszik (táp, bekötés, felcserélt SDA/SCL, rossz típus – pl. SPI-s változat).
- **A Microchip MCP2221 Utility (vagy más program) ne fusson közben!** A DLL kizárólagosan nyitja meg az eszközt; ha más használja, „in use by another application” hibát ad. Párhuzamos használatnál az I2C motor beragad.
- A DLL csak az MCP2221 USB HID interfészét használja, a COM portot (és a Bluetooth-os virtuális COM portokat) nem – ezek nem zavarják.
- Ha egy előző program félbehagyott egy átvitelt, az `abp_open` automatikusan helyreállítja az MCP2221 I2C motorját (cancel, végső esetben szoftveres chip reset).
