#define _POSIX_C_SOURCE 200809L
#include "gauge_core.h"
#include <ctype.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

uint64_t bd_mono_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

/* Payload bytes only, after the 62 DID prefix. Formula provenance: SIGNALS.md.
   This car answered these DIDs; calibration/meaning still requires validation. */
int bd_decode_did(unsigned did, const unsigned char *p, size_t n, double *out) {
    unsigned r;
    double x, lo, hi;
    if (!p || !out || n != (did == 0x580f ? 1u : 2u)) return 0;
    r = did == 0x580f ? p[0] : ((unsigned)p[0] << 8) | p[1];
    switch (did) {
    case 0x4201: x = r / 256.0; lo = 40; hi = 115; break; /* ambient kPa */
    case 0x4205: x = r / 128.0; lo = 20; hi = 450; break; /* absolute kPa */
    case 0x5889: x = r * 16.0 / 65535.0; lo = .5; hi = 2; break; /* lambda */
    case 0x4a49:
        /* This car returned FFFF. It can represent signed -0.1 or an unavailable
           value: do not display a precise number until independently validated.
           Other signed negatives remain valid, including FFFE (-0.2). */
        if (r == 65535) return 0;
        x = (r & 0x8000 ? (int)r - 65536 : (int)r) / 10.0;
        lo = -64; hi = 64; break;
    case 0x580f: if (r == 255) return 0; x = r * .75 - 48; lo = -48; hi = 143.25; break;
    case 0xda12: x = (double)r - 48; lo = -48; hi = 180; break;
    case 0x56d7: if (r == 65535) return 0; x = r / 50.0; lo = 0; hi = 500; break; /* rail bar */
    case 0x586f: if (r == 65535) return 0; x = r / 1000.0; lo = 0; hi = 20; break; /* oil bar */
    case 0x4300: if (r == 65535) return 0; x = r / 10.0 - 273.15; lo = -48; hi = 150; break;
    default: return 0;
    }
    if (!isfinite(x) || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

int bd_decode_scaled(unsigned width, int is_signed, const unsigned char *p, size_t n,
                      double mul, double div, double add, double lo, double hi, double *out) {
    unsigned r; long v; double x;
    if (!p || !out || (width != 1 && width != 2) || n != width || div == 0) return 0;
    r = width == 1 ? p[0] : ((unsigned)p[0] << 8) | p[1];
    if (r == (width == 1 ? 0xFFu : 0xFFFFu)) return 0; /* all-ones: unavailable, as with the DIDs above */
    v = is_signed ? (width == 1 ? (signed char)r : (short)r) : (long)r;
    x = (double)v * mul / div + add;
    if (!isfinite(x) || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

/* Mode 01 data bytes only, after the 41 <pid> prefix. SAE J1979 formulas.
   Read at idle on an F22 M240i (B58 Gen 1, NBTevo_S19322I): 5C 94 -> 108 C,
   42 39 F8 -> 14.840 V, both agreeing with the car. */
int bd_decode_obd(unsigned pid, const unsigned char *p, size_t n, double *out) {
    double x, lo, hi;
    if (!p || !out) return 0;
    switch (pid) {
    case 0x04: case 0x11: case 0x2f: case 0x49: case 0x4c:
        if (n != 1) return 0;
        x = p[0] * (100.0 / 255); lo = 0; hi = 100; break;
    case 0x06: case 0x07: case 0x08: case 0x09:
        if (n != 1) return 0;
        x = ((int)p[0] - 128) * (100.0 / 128); lo = -100; hi = 100; break;
    case 0x0e:
        if (n != 1) return 0;
        x = p[0] / 2.0 - 64; lo = -64; hi = 63.5; break;
    case 0x24: /* wide-range O2 sensor 1: lambda in the first two bytes, its voltage after */
        if (n != 4) return 0;
        x = (((unsigned)p[0] << 8) | p[1]) / 32768.0; lo = 0; hi = 2; break;
    case 0x3c: case 0x43: case 0x44:
        if (n != 2) return 0;
        x = ((unsigned)p[0] << 8) | p[1];
        if (pid == 0x3c) { x = x / 10 - 40; lo = -40; hi = 6513.5; }
        else if (pid == 0x43) { x *= 100.0 / 255; lo = 0; hi = 25700; }
        else { x /= 32768; lo = 0; hi = 2; }
        break;
    case 0x05: case 0x0f: case 0x46:
        if (n != 1) return 0;
        x = (double)p[0] - 40; lo = -40; hi = 215; break;
    case 0x0b: case 0x0d: case 0x33:
        if (n != 1) return 0;
        x = p[0]; lo = 0; hi = 255; break;
    case 0x0c: case 0x10: case 0x23: case 0x5e:
        if (n != 2) return 0;
        x = ((unsigned)p[0] << 8) | p[1];
        x *= pid == 0x0c ? .25 : pid == 0x10 ? .01 : pid == 0x23 ? .1 : .05;
        lo = 0; hi = 65535; break;
    case 0x5c: /* engine oil temperature, A - 40 C; the top of the raw range is implausible */
        if (n != 1) return 0;
        x = (double)p[0] - 40; lo = -40; hi = 170; break;
    case 0x42: /* control module voltage, (256 A + B) / 1000 V */
        if (n != 2) return 0;
        x = (((unsigned)p[0] << 8) | p[1]) / 1000.0; lo = 6; hi = 18; break;
    default: return 0;
    }
    if (!isfinite(x) || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

enum { NUMERIC_RADIX_SIZE = 32 };

/* Use libc's conversion/rounding without changing the HMI's global locale.
   A bounded snapshot also supports multibyte decimal separators. */
static int numeric_radix(char radix[NUMERIC_RADIX_SIZE]) {
    const struct lconv *locale=localeconv();
    const char *point=locale ? locale->decimal_point : NULL;
    size_t n=0;
    if (!point) return 0;
    while (point[n] && n+1<NUMERIC_RADIX_SIZE) { radix[n]=point[n]; ++n; }
    if (!n || point[n]) return 0;
    radix[n]=0;
    return 1;
}

static int fixed_decimal(double value, const char *radix, char *out, size_t size) {
    char *p;
    const size_t width=strlen(radix);
    int n=snprintf(out,size,"%.6f",value);
    if (n<0 || (size_t)n>=size) return 0;
    p=out;
    if (*p=='-') ++p;
    if (*p<'0' || *p>'9') return 0; /* includes nonfinite input */
    while (*p>='0' && *p<='9') ++p;
    if (strncmp(p,radix,width) || strlen(p+width)!=6) return 0;
    for (unsigned i=0;i<6;++i)
        if (p[width+i]<'0' || p[width+i]>'9') return 0;
    memmove(p+1,p+width,7); /* six fractional digits and terminator */
    *p='.';
    return 1;
}

int bd_encode(const bd_frame *f, char *out, size_t len) {
    int n;
    size_t used;
    unsigned i;
    char radix[NUMERIC_RADIX_SIZE], number[BD_MAX_PACKET];
    if (!f || !out || !len || !numeric_radix(radix)) return -1;
    const char *version = "NBGB";
    n = snprintf(out, len, "%s %lu %u %llu %llu", version,
                 (unsigned long)f->seq, f->demo, (unsigned long long)f->valid,
                 (unsigned long long)f->sent_ms);
    if (n < 0 || (size_t)n >= len) return -1;
    used = (size_t)n;
    for (i = 0; i < BD_COUNT; ++i) {
        if (!fixed_decimal(f->value[i],radix,number,sizeof number)) return -1;
        n = snprintf(out+used, len-used, " %s %u", number, f->age_ms[i]);
        if (n < 0 || (size_t)n >= len-used) return -1;
        used += (size_t)n;
    }
    if (len-used < 2) return -1;
    out[used++] = '\n';
    out[used] = 0;
    return (int)used;
}

static int unsigned_field(char **cursor, uint64_t max, uint64_t *out) {
    char *p=*cursor, *end;
    unsigned long long value;
    while (isspace((unsigned char)*p)) ++p;
    /* scanf unsigned conversions accept negatives and wrap oversized values. */
    if (!isdigit((unsigned char)*p)) return 0;
    errno=0; value=strtoull(p,&end,10);
    if (errno==ERANGE || end==p || (*end && !isspace((unsigned char)*end)) || value>max) return 0;
    *cursor=end; *out=(uint64_t)value; return 1;
}
static int double_field(char **cursor, double *out, double limit, const char *radix) {
    char number[BD_MAX_PACKET+NUMERIC_RADIX_SIZE];
    char *p=*cursor, *end;
    size_t used=0, width=strlen(radix);
    unsigned points=0;
    double value;
    while (isspace((unsigned char)*p)) ++p;
    while (*p && !isspace((unsigned char)*p)) {
        /* Preserve decimal/exponent/hex grammar, but never accept a localized
           separator or grouping in the ASCII wire format. */
        if (!strchr("0123456789abcdefABCDEFxXpP+-.",*p)) return 0;
        if (*p=='.') {
            if (++points>1 || used+width>=sizeof number) return 0;
            memcpy(number+used,radix,width); used+=width;
        } else {
            if (used+1>=sizeof number) return 0;
            number[used++]=*p;
        }
        ++p;
    }
    number[used]=0;
    errno=0; value=strtod(number,&end);
    if (errno==ERANGE || end==number || *end ||
        !isfinite(value) || fabs(value)>limit) return 0;
    *cursor=p; *out=value; return 1;
}

int bd_parse(const char *data, size_t len, bd_frame *out) {
    char b[BD_MAX_PACKET];
    char radix[NUMERIC_RADIX_SIZE];
    char *cursor;
    bd_frame f;
    uint64_t integer;
    unsigned i, fields;
    if (!data || !out || len == 0 || len >= sizeof b || memchr(data, 0, len) ||
        !numeric_radix(radix)) return 0;
    memcpy(b, data, len); b[len] = 0;
    memset(&f, 0, sizeof f);
    if (len<5 || !isspace((unsigned char)b[4])) return 0;
    int upstream_ic = 0;
    if (!memcmp(b,"NBGB",4)) fields=BD_COUNT;
    else if (!memcmp(b,"NBGA",4)) fields=41;
    else if (!memcmp(b,"NBG9",4)) fields=40;
    else if (!memcmp(b,"NBG8",4)) {
        unsigned tokens=0;
        const char *p=b+4;
        while (*p) {
            while (isspace((unsigned char)*p)) ++p;
            if (!*p) break;
            ++tokens;
            while (*p && !isspace((unsigned char)*p)) ++p;
        }
        /* Upstream appended intercooler coolant at slot 31; the N57 branch
         * had already used that version for its original 39-channel layout. */
        upstream_ic=tokens==4+2*32;
        fields=upstream_ic ? 32 : 39;
    }
    else if (!memcmp(b,"NBG7",4)) fields=31;
    else if (!memcmp(b,"NBG6",4)) fields=22;
    else if (!memcmp(b,"NBG5",4)) fields=11;
    else if (!memcmp(b,"NBG4",4)) fields=9;
    else
    if (!memcmp(b,"NBG3",4)) fields=8;
    else if (!memcmp(b,"NBG2",4)) fields=5;
    else return 0;
    cursor=b+4;
    if (!unsigned_field(&cursor,UINT32_MAX,&integer)) return 0;
    f.seq=(uint32_t)integer;
    if (!unsigned_field(&cursor,1,&integer)) return 0;
    f.demo=(unsigned)integer;
    if (!unsigned_field(&cursor,BD_BIT(fields)-1,&integer)) return 0;
    f.valid=integer;
    if (upstream_ic) f.valid=(f.valid & (BD_BIT(31)-1)) | ((f.valid & BD_BIT(31)) ? BD_BIT(BD_IC_COOLANT) : 0);
    if (!unsigned_field(&cursor,UINT64_MAX,&f.sent_ms)) return 0;
    for (i = 0; i < fields; ++i) {
        const unsigned channel=upstream_ic && i==31 ? BD_IC_COOLANT : i;
        double limit=20000;
        if (channel==BD_ABS_LOAD) limit=25700;
        if (channel==BD_DPF_REGEN_DIST) limit=2000000;
        if (!double_field(&cursor,&f.value[channel],limit,radix) || !unsigned_field(&cursor,999999,&integer)) return 0;
        f.age_ms[channel]=(unsigned)integer;
    }
    while (isspace((unsigned char)*cursor)) ++cursor;
    if (*cursor) return 0;
    *out=f;
    return 1;
}

int bd_is_fresh(const bd_frame *f, unsigned i, uint64_t elapsed) {
    unsigned limit = i==BD_IAT || i==BD_TRANS || i==BD_COOLANT ? BD_TEMP_STALE_MS
                   : BD_STALE_MS;
    if (i == BD_ETHANOL) limit = 6500;
    if (i >= BD_OIL_TEMP) limit = BD_TEMP_STALE_MS;
    if (i == BD_TORQUE || i == BD_POWER || i == BD_REL_TORQUE_DDE) limit = BD_STALE_MS;
    return i < BD_COUNT && (f->valid & BD_BIT(i)) &&
        elapsed < limit && f->age_ms[i] < limit - elapsed;
}

enum signal_unit { NUMBER, PRESSURE_PSI, PRESSURE_BAR, PRESSURE_KPA, DEGREES,
                   TEMPERATURE, PERCENT, VOLTS, RPM, SPEED, MASS_FLOW, FUEL_FLOW,
                   GRAMS, PRESSURE_HPA, DISTANCE_M, TORQUE_NM, POWER_KW, LITRES };
static const struct { const char *name; double lo, hi; enum signal_unit unit; } signals[] = {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) {name, lo, hi, unit},
#include "boost_signals.def"
#undef SIGNAL
};

const char *bd_name(unsigned i) { return i < BD_COUNT ? signals[i].name : ""; }

double bd_display_value(unsigned i, double x, int metric) {
    if (i >= BD_COUNT) return x;
    switch (signals[i].unit) {
    case PRESSURE_PSI: return metric ? x / 14.5037738 : x;
    case PRESSURE_BAR: return metric ? x : x * 14.5037738;
    case PRESSURE_KPA: return metric ? x : x * .145037738;
    case TEMPERATURE: return metric ? x : x * 1.8 + 32;
    case SPEED: return metric ? x : x / 1.609344;
    case PRESSURE_HPA: return metric ? x : x * .0145037738;
    case DISTANCE_M: return metric ? x / 1000 : x / 1609.344;
    case TORQUE_NM: return metric ? x : x / 1.3558179483;
    case POWER_KW: return metric ? x : x / .7456998716;
    case LITRES: return metric ? x : x / 3.785411784;
    default: return x;
    }
}

const char *bd_unit(unsigned i, int metric) {
    if (i >= BD_COUNT) return "";
    switch (signals[i].unit) {
    case PRESSURE_PSI: case PRESSURE_BAR: return metric ? "bar" : "psi";
    case PRESSURE_KPA: return metric ? "kPa" : "psi";
    case DEGREES: return "deg";
    case TEMPERATURE: return metric ? "\260C" : "\260F";
    case PERCENT: return "%";
    case VOLTS: return "V";
    case RPM: return "rpm";
    case SPEED: return metric ? "km/h" : "mph";
    case MASS_FLOW: return "g/s";
    case FUEL_FLOW: return "L/h";
    case GRAMS: return "g";
    case PRESSURE_HPA: return metric ? "hPa" : "psi";
    case DISTANCE_M: return metric ? "km" : "mi";
    case TORQUE_NM: return metric ? "Nm" : "lb-ft";
    case POWER_KW: return metric ? "kW" : "hp";
    case LITRES: return metric ? "L" : "US gal";
    default: return "";
    }
}

int bd_is_pressure(unsigned i) {
    return i < BD_COUNT && (signals[i].unit==PRESSURE_PSI ||
                            signals[i].unit==PRESSURE_BAR || signals[i].unit==PRESSURE_KPA);
}

double bd_display_selected(unsigned i, double x, unsigned selection) {
    if (!bd_is_pressure(i)) return bd_display_value(i, x, selection != 0);
    double bar = signals[i].unit==PRESSURE_PSI ? x / 14.5037738 :
                 signals[i].unit==PRESSURE_KPA ? x / 100.0 : x;
    return selection==2 ? bar * 100.0 : selection==1 ? bar : bar * 14.5037738;
}

const char *bd_unit_selected(unsigned i, unsigned selection) {
    if (!bd_is_pressure(i)) return bd_unit(i, selection != 0);
    return selection==2 ? "kPa" : selection==1 ? "bar" : "psi";
}

void bd_format_value(unsigned i, double value, int metric, char *out, size_t len) {
    const char *unit=bd_unit(i,metric);
    double reading=bd_display_value(i,value,metric);
    int decimals=1;
    if (i==BD_BOOST && fabs(reading)<0.05) reading=0;
    if (i==BD_BATTERY || i==BD_LAMBDA_TARGET) decimals=2;
    if (i==BD_RPM || i==BD_RAIL || i==BD_ETHANOL || i==BD_TORQUE ||
        i==BD_EGT_PRE_DPF || i==BD_EGT_PRE_CAT) decimals=0;
    snprintf(out,len,"%.*f%s%s",decimals,reading,*unit && *unit!='%' ? " " : "",unit);
}

int bd_bar(unsigned i, double x) {
    if (i >= BD_COUNT || !isfinite(x)) return 0;
    double y = (x - signals[i].lo) * 1000 / (signals[i].hi - signals[i].lo);
    if (y < 0) y = 0;
    if (y > 1000) y = 1000;
    return (int)(y + .5);
}
