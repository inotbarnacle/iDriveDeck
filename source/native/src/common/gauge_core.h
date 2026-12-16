#ifndef BOOSTDECK_CORE_H
#define BOOSTDECK_CORE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) BD_##id,
#include "boost_signals.def"
#undef SIGNAL
    BD_COUNT
};
typedef uint64_t bd_mask;
#define BD_BIT(i) (UINT64_C(1) << (i))
#define BD_ALL_SIGNALS (BD_BIT(BD_COUNT) - 1)
typedef char bd_channels_fit_mask[BD_COUNT < 64 ? 1 : -1];
const char *bd_name(unsigned i);
enum { BD_MAX_PACKET = 2048, BD_STALE_MS = 2500, BD_TEMP_STALE_MS = 3500,
       BD_UDP_PORT = 42860 };
typedef struct {
    uint32_t seq;
    unsigned demo;
    bd_mask valid;
    uint64_t sent_ms; /* sender CLOCK_MONOTONIC, shared by processes on the same QNX node */
    double value[BD_COUNT]; /* Canonical units from boost_signals.def; distance in metres. */
    unsigned age_ms[BD_COUNT];
} bd_frame;
uint64_t bd_mono_ms(void);
int bd_decode_did(unsigned did, const unsigned char *data, size_t len, double *out);
/* Same contract as bd_decode_did, for a (did, scale) pair identified at runtime from the SGBD a
   car's DME reports to 22 F150 instead of the dme8ff_r default. width is 1 or 2 bytes; an all-ones
   payload of that width is treated as unavailable, matching bd_decode_did's existing DIDs. */
int bd_decode_scaled(unsigned width, int is_signed, const unsigned char *data, size_t len,
                      double mul, double div, double add, double lo, double hi, double *out);
/* Standard OBD-II mode 01 PIDs (SAE J1979): data bytes after the "41 <pid>" prefix. */
int bd_decode_obd(unsigned pid, const unsigned char *data, size_t len, double *out);
int bd_encode(const bd_frame *f, char *out, size_t len);
int bd_parse(const char *data, size_t len, bd_frame *out);
int bd_is_fresh(const bd_frame *f, unsigned i, uint64_t elapsed_ms);
int bd_is_pressure(unsigned i);
double bd_display_selected(unsigned i, double value, unsigned selection);
const char *bd_unit_selected(unsigned i, unsigned selection);
double bd_display_value(unsigned i, double value, int metric);
int bd_bar(unsigned i, double value); /* normalized 0..1000, independent of units */
const char *bd_unit(unsigned i, int metric);
void bd_format_value(unsigned i, double value, int metric, char *out, size_t len);
#ifdef __cplusplus
}
#endif
#endif
