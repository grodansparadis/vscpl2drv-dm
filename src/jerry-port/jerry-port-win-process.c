/*
 * jerry_port_init and jerry_port_sleep for Windows. They take the place of
 * JerryScript's win/jerry-port-win-process.c, whose jerry_port_init changes
 * the stdio buffering and error reporting of the whole process (not what a
 * driver should do) and does not build with the current Windows SDK.
 */
#include "jerryscript-port.h"

#if defined(_WIN32)
#include <windows.h>

void
jerry_port_init(void)
{
}

void
jerry_port_sleep(uint32_t sleep_time)
{
  Sleep(sleep_time);
}
#endif
