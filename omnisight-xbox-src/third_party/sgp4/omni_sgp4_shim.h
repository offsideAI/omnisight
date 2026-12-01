#ifndef OMNI_SGP4_SHIM_H
#define OMNI_SGP4_SHIM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bytes one propagator record needs; callers allocate it (8-byte aligned). */
size_t omni_sgp4_record_size(void);

/* Initialise a record from mean elements. Angles in radians, mean motion in
 * radians per minute. Returns the SGP4 error code (0 = ok). */
int omni_sgp4_init(void *record, double epochJd, double epochJdFrac, double bstar, double incloRad,
                   double nodeoRad, double ecco, double argpoRad, double moRad, double noKozaiRadPerMin);

/* Position (km) and velocity (km/s) in TEME at `minutesSinceEpoch`. Returns the
 * SGP4 error code (0 = ok). */
int omni_sgp4_propagate(void *record, double minutesSinceEpoch, double r[3], double v[3]);

/* Greenwich mean sidereal time, radians, for a UT1 Julian date. */
double omni_sgp4_gstime(double jdUt1);

#ifdef __cplusplus
}
#endif

#endif
