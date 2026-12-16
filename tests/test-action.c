/*
  test-action.c

  A library for the library action, used by test-dm. It is also an example of
  a library action.

  This file is part of the VSCP (https://www.vscp.org)

  The MIT License (MIT)

  Copyright (C) 2000-2026 Ake Hedman and contributors, the VSCP project
  <info@vscp.org>
*/

#include <stdio.h>
#include <string.h>

#include "vscpl2drv-dm-action.h"

/* Sends CLASS1.INFORMATION (20), type 3 (ON) with the event's class, whether
   it has a value, the value (rounded) and the length of the argument */
VSCPL2DRV_DM_ACTION_EXPORT int
dm_echo(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host)
{
  char text[160];
  int value = event->has_value ? (int) (event->value + (event->value < 0 ? -0.5 : 0.5)) : 0;
  snprintf(text,
           sizeof(text),
           "{\"class\":20,\"type\":3,\"data\":[%d,%d,%d,%d]}",
           event->vscp_class & 0xFF,
           event->has_value,
           value & 0xFF,
           (int) strlen(argument) & 0xFF);
  if (NULL == strstr(host->event_json(event), "\"class\"")) {
    return 9;
  }
  host->log(host->context, VSCPL2DRV_DM_LOG_INFO, argument);
  return host->send(host->context, text);
}

/* Fails: the row counts an error */
VSCPL2DRV_DM_ACTION_EXPORT int
dm_fail(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host)
{
  (void) event;
  (void) argument;
  (void) host;
  return 7;
}

/* Disables the row named in the argument */
VSCPL2DRV_DM_ACTION_EXPORT int
dm_disable(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host)
{
  (void) event;
  return host->enable_row(host->context, argument, 0);
}

/* Does nothing: for measuring the cost of a call */
VSCPL2DRV_DM_ACTION_EXPORT int
dm_nothing(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host)
{
  (void) event;
  (void) argument;
  (void) host;
  return 0;
}
