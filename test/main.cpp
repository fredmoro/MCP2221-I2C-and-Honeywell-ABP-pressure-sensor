// AbpTest - console test program for the AbpMcp2221 DLL.
// Continuously prints the pressure of a Honeywell ABPLANT015PD2A5 in mbar.

#include "abp_mcp2221.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

std::atomic<bool> g_stop{false};

BOOL WINAPI ctrlHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop = true;
        return TRUE;
    }
    return FALSE;
}

struct Options {
    AbpConfig cfg = abp::Sensor::defaultConfig();
    unsigned  intervalMs = 500;
    long      count = 0;       // 0 = endless
    int       zeroSamples = 0; // >0: average N samples as zero offset
    bool      hasOffset = false;
    double    offset = 0.0;    // --offset: saved zero offset in mbar
    bool      raw = false;
    bool      list = false;
    bool      scan = false;
};

void usage() {
    std::printf(
        "Használat: AbpTest [opciók]\n"
        "  -d, --device N     MCP2221 sorszáma (alap: 0)\n"
        "  -a, --addr HEX     szenzor I2C címe (alap: 0x28)\n"
        "  -s, --speed HZ     I2C sebesség 47000..400000 (alap: 100000)\n"
        "  -i, --interval MS  mintavételi idő ms-ban (alap: 500)\n"
        "  -n, --count N      ennyi mérés után kilép (alap: 0 = végtelen)\n"
        "  -z, --zero [N]     nullázás N minta átlagával (alap N: 50) - mindkét csonk\n"
        "                     azonos nyomáson legyen!\n"
        "  -o, --offset MBAR  korábban mért nullpont-offset beállítása\n"
        "  -r, --raw          nyers számlálóértékek és státusz kiírása\n"
        "  -l, --list         csatlakoztatott MCP2221 eszközök száma\n"
        "      --scan         I2C busz feltérképezése (0x08..0x77), hibakereséshez\n"
        "  -h, --help         ez a súgó\n"
        "Leállítás: Ctrl+C\n");
}

bool parseArgs(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Hiányzó érték: %s\n", name);
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-d" || a == "--device")        o.cfg.device_index = std::atoi(next("--device"));
        else if (a == "-a" || a == "--addr")     o.cfg.i2c_address = static_cast<uint8_t>(std::strtoul(next("--addr"), nullptr, 0));
        else if (a == "-s" || a == "--speed")    o.cfg.i2c_speed_hz = std::strtoul(next("--speed"), nullptr, 0);
        else if (a == "-i" || a == "--interval") o.intervalMs = std::strtoul(next("--interval"), nullptr, 0);
        else if (a == "-n" || a == "--count")    o.count = std::atol(next("--count"));
        else if (a == "-r" || a == "--raw")      o.raw = true;
        else if (a == "-l" || a == "--list")     o.list = true;
        else if (a == "--scan")                  o.scan = true;
        else if (a == "-z" || a == "--zero") {
            o.zeroSamples = 50;
            if (i + 1 < argc && argv[i + 1][0] != '-') o.zeroSamples = std::atoi(argv[++i]);
            if (o.zeroSamples < 1) o.zeroSamples = 1;
        }
        else if (a == "-o" || a == "--offset") {
            o.offset = std::atof(next("--offset"));
            o.hasOffset = true;
        }
        else if (a == "-h" || a == "--help" || a == "/?") { usage(); std::exit(0); }
        else {
            std::fprintf(stderr, "Ismeretlen opció: %s\n\n", a.c_str());
            usage();
            return false;
        }
    }
    return true;
}

void printTime() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::printf("%02u:%02u:%02u.%03u", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(ctrlHandler, TRUE);

    Options opt;
    if (!parseArgs(argc, argv, opt)) return 2;

    std::printf("Honeywell ABPLANT015PD2A5 + MCP2221 teszt  (AbpMcp2221.dll v%s)\n", abp_version());

    const int devices = abp::Sensor::deviceCount();
    if (opt.list) {
        std::printf("Talált MCP2221 eszközök: %d\n", devices);
        return 0;
    }

    if (opt.scan) {
        uint8_t found[112];
        const int n = abp_i2c_scan(&opt.cfg, found, 112);
        if (n < 0) {
            std::fprintf(stderr, "HIBA: %s - %s\n", abp_result_string(n), abp_last_error());
            return 1;
        }
        std::printf("MCP2221 #%d: megtalálva és megnyitva (USB HID interfész - a COM port nem számít)\n",
                    opt.cfg.device_index);
        std::printf("Vonalak nyugalmi szintje: %s (1 = magas, felhúzó ellenállás rendben)\n",
                    abp_last_error());
        std::printf("I2C busz (%u Hz): %d I2C eszköz válaszolt", opt.cfg.i2c_speed_hz, n);
        for (int k = 0; k < n && k < 112; ++k) std::printf("%s0x%02X", k ? ", " : ": ", found[k]);
        std::printf("\n");
        if (n == 0)
            std::printf("=> Az MCP2221 működik, de a buszon nincs válaszoló szenzor "
                        "(táp, GND, SDA/SCL bekötés).\n");
        return n > 0 ? 0 : 1;
    }

    try {
        abp::Sensor sensor(opt.cfg);
        std::printf("MCP2221 #%d megnyitva, szenzor cím 0x%02X, I2C %u Hz, tartomány %.0f..%.0f psi (%.1f..%.1f mbar)\n",
                    opt.cfg.device_index, opt.cfg.i2c_address, opt.cfg.i2c_speed_hz,
                    opt.cfg.pmin_psi, opt.cfg.pmax_psi,
                    opt.cfg.pmin_psi * 68.947572931683, opt.cfg.pmax_psi * 68.947572931683);

        if (opt.hasOffset) {
            sensor.setOffset(opt.offset);
            std::printf("Nullpont-offset beállítva: %+.3f mbar\n", sensor.offset());
        }
        if (opt.zeroSamples > 0) {
            std::printf("Nullázás %d mintából (mindkét csonk azonos nyomáson!)... ", opt.zeroSamples);
            std::fflush(stdout);
            const double off = sensor.zero(opt.zeroSamples);
            std::printf("offset = %+.3f mbar  (később: --offset %.3f)\n", off, off);
        }

        std::printf("Mérés indul (Ctrl+C a leállításhoz)\n\n");

        long   index = 0, okCount = 0, errCount = 0;
        double minV = 1e300, maxV = -1e300, sumV = 0.0;

        while (!g_stop && (opt.count == 0 || index < opt.count)) {
            ++index;
            const ULONGLONG t0 = GetTickCount64();
            AbpReading r{};
            int rc = abp_read(sensor.handle(), &r);

            std::printf("%6ld  ", index);
            printTime();
            if (rc >= 0) {
                const double p = r.pressure_mbar; // already zero-corrected by the DLL
                std::printf("   P = %+10.3f mbar   T = %6.1f °C", p, r.temperature_c);
                if (opt.raw)
                    std::printf("   [cnt %5u, tcnt %4u, st %u, nyers %+.3f mbar]",
                                r.pressure_counts, r.temperature_counts, r.status,
                                r.pressure_mbar + r.offset_mbar);
                if (rc == ABP_WARN_STALE_DATA) std::printf("   (stale)");
                std::printf("\n");

                ++okCount;
                sumV += p;
                if (p < minV) minV = p;
                if (p > maxV) maxV = p;
            } else {
                ++errCount;
                std::printf("   HIBA: %s - %s\n", abp_result_string(rc), abp_last_error());
            }
            std::fflush(stdout);

            // wait for the rest of the interval, but react quickly to Ctrl+C
            while (!g_stop && GetTickCount64() - t0 < opt.intervalMs) Sleep(10);
        }

        std::printf("\nÖsszesen %ld mérés, %ld sikeres, %ld hibás\n", index, okCount, errCount);
        if (okCount > 0)
            std::printf("min %+.3f mbar   max %+.3f mbar   átlag %+.3f mbar\n",
                        minV, maxV, sumV / okCount);
        return errCount == 0 ? 0 : 1;
    } catch (const abp::Error& e) {
        std::fprintf(stderr, "\nHIBA (%d): %s\n", e.code(), e.what());
        if (e.code() == ABP_ERR_NOT_FOUND)
            std::fprintf(stderr, "Ellenőrizd, hogy az MCP2221 csatlakoztatva van-e (Eszközkezelő: HID / USB I/O).\n");
        else if (e.code() == ABP_ERR_I2C_NACK)
            std::fprintf(stderr, "A szenzor nem válaszol: SDA/SCL bekötés, felhúzó ellenállások, 5 V táp, cím (0x28).\n");
        return 1;
    }
}
