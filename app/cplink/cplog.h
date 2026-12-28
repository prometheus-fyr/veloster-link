/*
 * cplog - shared diagnostic log for the dongle path (cpusb/cplink/cppush/cpaudio).
 * Writes ASCII lines to \MD\cplink_log.txt. If no USB stick (\MD) is mounted it does NOTHING, so
 * normal driving leaves no log; plug a stick in to capture a full trace of the next dongle session.
 */
#ifndef CPLOG_H
#define CPLOG_H
void cplog(const char *fmt, ...);
#endif
