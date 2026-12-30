/* cpgps.h - the car's position for the phone, as NMEA sentences, once a second.
 * Taken from the unit's own GPS process (jupiter), the value it corrects with gyro and wheel pulses (dead reckoning), so it
 * goes on in tunnels. Reads shared memory and sends jupiter the navigation's own request; the GPS port is not touched. */
#ifndef CPGPS_H
#define CPGPS_H
#include <windows.h>

/* n > 0: GPGGA and GPRMC for this second. n = 0: there is no position any more. Called on cpgps's thread */
typedef void (*cpgps_sink_t)(const char *nmea, int n, void *ctx);
void cpgps_set(int on, cpgps_sink_t sink, void *ctx);
#endif
