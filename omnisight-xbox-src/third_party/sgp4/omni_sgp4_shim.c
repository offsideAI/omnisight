/* A C-only doorway to the vendored SGP4, so C++ code never includes SGP4.h
 * (which defines `pi`, `TRUE` and, outside C99, a `bool` typedef). */
#include <string.h>

#include "SGP4.h"
#include "omni_sgp4_shim.h"

size_t omni_sgp4_record_size(void) { return sizeof(ElsetRec); }

int omni_sgp4_init(void *record, double epochJd, double epochJdFrac, double bstar, double incloRad,
                   double nodeoRad, double ecco, double argpoRad, double moRad, double noKozaiRadPerMin) {
    ElsetRec *rec = (ElsetRec *)record;
    memset(rec, 0, sizeof(ElsetRec));
    rec->whichconst = wgs72; /* the constants TLEs are fitted with */
    rec->jdsatepoch = epochJd;
    rec->jdsatepochF = epochJdFrac;
    rec->bstar = bstar;
    rec->inclo = incloRad;
    rec->nodeo = nodeoRad;
    rec->ecco = ecco;
    rec->argpo = argpoRad;
    rec->mo = moRad;
    rec->no_kozai = noKozaiRadPerMin;
    sgp4init('i', rec); /* 'i': improved mode, as satellite.js uses */
    return rec->error;
}

int omni_sgp4_propagate(void *record, double minutesSinceEpoch, double r[3], double v[3]) {
    ElsetRec *rec = (ElsetRec *)record;
    rec->error = 0;
    sgp4(rec, minutesSinceEpoch, r, v);
    return rec->error;
}

double omni_sgp4_gstime(double jdUt1) { return gstime(jdUt1); }
