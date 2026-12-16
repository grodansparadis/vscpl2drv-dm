/*
 * jerry_port_sleep for Windows. It takes the place of JerryScript's
 * win/jerry-port-win-process.c, whose jerry_port_init changes the stdio
 * buffering and error reporting of the whole process (not what a driver
 * should do) and does not build with the current Windows SDK. The
 * jerry_port_init that does nothing comes from common/jerry-port-process.c.
 */
#include "jerryscript-port.h"

#if defined(_WIN32)
#include <windows.h>

void
jerry_port_sleep(uint32_t sleep_time)
{
  Sleep(sleep_time);
}
#endif
