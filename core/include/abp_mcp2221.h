/*
 * AbpMcp2221 - Honeywell ABP series I2C pressure sensor driver over a
 *              Microchip MCP2221/MCP2221A USB-I2C bridge (Windows, HID).
 *
 * Default configuration targets the ABPLANT015PD2A5:
 *   - I2C address 0x28   ("2" in the part number)
 *   - -15 .. +15 psi differential ("015PD")
 *   - Transfer function A: 10 % .. 90 % of 2^14 counts
 *   - 5.0 V supply
 *
 * Plain C ABI so the DLL can be used from C, C++, C#, Python (ctypes), etc.
 * A header-only C++ RAII wrapper is available in abp_mcp2221.hpp.
 */
#ifndef ABP_MCP2221_H
#define ABP_MCP2221_H

#include <stdint.h>

#if defined(_WIN32)
#  if defined(ABPMCP_BUILD_DLL)
#    define ABPMCP_API __declspec(dllexport)
#  elif defined(ABPMCP_STATIC)
#    define ABPMCP_API
#  else
#    define ABPMCP_API __declspec(dllimport)
#  endif
#  define ABPMCP_CALL __cdecl
#else
#  define ABPMCP_API
#  define ABPMCP_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Return codes. >= 0: success (reading is valid), < 0: error. */
enum AbpResult {
    ABP_OK                  =  0,
    ABP_WARN_STALE_DATA     =  1,  /* sensor returned the previous sample again */
    ABP_ERR_INVALID_ARG     = -1,
    ABP_ERR_NOT_FOUND       = -2,  /* no MCP2221 with the given VID/PID/index */
    ABP_ERR_USB_IO          = -3,  /* USB HID communication failed */
    ABP_ERR_TIMEOUT         = -4,  /* MCP2221 / I2C transfer timed out */
    ABP_ERR_I2C_NACK        = -5,  /* sensor did not acknowledge its address */
    ABP_ERR_I2C_BUSY        = -6,  /* MCP2221 I2C engine stuck / bus busy */
    ABP_ERR_SENSOR_CMD_MODE = -7,  /* sensor status bits = 01 (command mode) */
    ABP_ERR_SENSOR_DIAG     = -8   /* sensor status bits = 11 (diagnostic fault) */
};

typedef struct AbpConfig {
    uint16_t usb_vid;            /* default 0x04D8 */
    uint16_t usb_pid;            /* default 0x00DD */
    int32_t  device_index;       /* n-th matching MCP2221, default 0 */
    uint8_t  i2c_address;        /* 7-bit address, default 0x28 */
    uint32_t i2c_speed_hz;       /* 47000 .. 400000, default 100000 */
    double   pmin_psi;           /* default -15.0 */
    double   pmax_psi;           /* default +15.0 */
    uint16_t output_min_counts;  /* default 1638  (10 % of 2^14) */
    uint16_t output_max_counts;  /* default 14745 (90 % of 2^14) */
    uint32_t timeout_ms;         /* per-transfer timeout, default 200 */
} AbpConfig;

typedef struct AbpReading {
    double   pressure_mbar;      /* zero-corrected: raw pressure - offset_mbar */
    double   pressure_psi;       /* zero-corrected, in psi */
    double   temperature_c;      /* only meaningful if the sensor has temperature output */
    uint16_t pressure_counts;    /* raw 14-bit bridge data */
    uint16_t temperature_counts; /* raw 11-bit temperature data */
    uint8_t  status;             /* sensor status bits: 0 normal, 1 cmd, 2 stale, 3 diag */
    double   offset_mbar;        /* zero offset applied to this reading
                                    (uncorrected value = pressure_mbar + offset_mbar) */
} AbpReading;

typedef struct AbpDevice AbpDevice; /* opaque handle */

/* Fill cfg with defaults for the ABPLANT015PD2A5 on the first MCP2221. */
ABPMCP_API void        ABPMCP_CALL abp_default_config(AbpConfig* cfg);

/* Number of attached MCP2221 devices (vid/pid 0 = default 0x04D8/0x00DD). */
ABPMCP_API int         ABPMCP_CALL abp_device_count(uint16_t vid, uint16_t pid);

/* Open the bridge, configure I2C speed and probe the sensor.
 * cfg may be NULL (defaults). On success *out receives the handle. */
ABPMCP_API int         ABPMCP_CALL abp_open(const AbpConfig* cfg, AbpDevice** out);

/* Read one sample. Thread-safe per handle. */
ABPMCP_API int         ABPMCP_CALL abp_read(AbpDevice* dev, AbpReading* out);

/* Zeroing (tare). Both pressure ports must be at the same pressure!
 * Averages `samples` valid readings (1..10000), stores the result as the
 * zero offset and from then on abp_read returns zero-corrected values.
 * offset_mbar_out may be NULL. */
ABPMCP_API int         ABPMCP_CALL abp_zero(AbpDevice* dev, int samples, double* offset_mbar_out);

/* Set a previously measured/saved zero offset (0 = no correction). */
ABPMCP_API int         ABPMCP_CALL abp_set_offset(AbpDevice* dev, double offset_mbar);

/* Current zero offset in mbar. */
ABPMCP_API int         ABPMCP_CALL abp_get_offset(AbpDevice* dev, double* offset_mbar);

/* Close the handle (NULL is allowed). */
ABPMCP_API void        ABPMCP_CALL abp_close(AbpDevice* dev);

/* Diagnostic I2C bus scan (0x08..0x77) on the MCP2221 selected by cfg
 * (usb_vid/pid, device_index, i2c_speed_hz; NULL = defaults). Do not call
 * while the same bridge is open with abp_open. Writes up to max_found
 * responding 7-bit addresses into found and returns how many responded,
 * or a negative AbpResult. */
ABPMCP_API int         ABPMCP_CALL abp_i2c_scan(const AbpConfig* cfg, uint8_t* found, int max_found);

/* Detailed text of the last error on the calling thread ("" if none). */
ABPMCP_API const char* ABPMCP_CALL abp_last_error(void);

/* Short text for an AbpResult code. */
ABPMCP_API const char* ABPMCP_CALL abp_result_string(int code);

/* Library version, e.g. "1.0.0". */
ABPMCP_API const char* ABPMCP_CALL abp_version(void);

#ifdef __cplusplus
}
#endif

#endif /* ABP_MCP2221_H */
