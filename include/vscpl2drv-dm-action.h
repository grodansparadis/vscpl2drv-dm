/*
  vscpl2drv-dm-action.h

  The interface of a library action of the vscpl2drv-dm decision matrix.

  A row with "action" : "library" and "argument" : "path;function;text" calls

    int function(const vscpl2drv_dm_event_t *event,
                 const char *argument,
                 const vscpl2drv_dm_host_t *host);

  in the shared library at path (a .so, .dylib or .dll), in the thread that
  matches the events: return quickly (start a thread of your own for slow
  work). Return 0 on success; any other value is counted as an error.

  All texts are UTF-8. The pointers are valid only during the call.

  This file is part of the VSCP (https://www.vscp.org)

  The MIT License (MIT)

  Copyright (C) 2000-2026 Ake Hedman and contributors, the VSCP project
  <info@vscp.org>

  Permission is hereby granted, free of charge, to any person obtaining a copy
  of this software and associated documentation files (the "Software"), to
  deal in the Software without restriction, including without limitation the
  rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
  sell copies of the Software, and to permit persons to whom the Software is
  furnished to do so, subject to the following conditions:

  The above copyright notice and this permission notice shall be included in
  all copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
  FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
  IN THE SOFTWARE.
*/

#ifndef VSCPL2DRV_DM_ACTION_H
#define VSCPL2DRV_DM_ACTION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The version of this interface: the event and host structures only grow */
#define VSCPL2DRV_DM_ACTION_VERSION 1

#ifdef _WIN32
#define VSCPL2DRV_DM_ACTION_EXPORT __declspec(dllexport)
#else
#define VSCPL2DRV_DM_ACTION_EXPORT __attribute__((visibility("default")))
#endif

/* Log levels for host->log */
#define VSCPL2DRV_DM_LOG_DEBUG 1
#define VSCPL2DRV_DM_LOG_INFO  2
#define VSCPL2DRV_DM_LOG_WARN  3
#define VSCPL2DRV_DM_LOG_ERROR 4

/* The event that made the row fire */
typedef struct {
  uint16_t version;     /* VSCPL2DRV_DM_ACTION_VERSION */
  uint16_t head;
  uint8_t priority;     /* 0 (highest) - 7 */
  uint16_t vscp_class;
  uint16_t vscp_type;
  uint32_t obid;
  uint32_t timestamp;   /* Microseconds */
  const char *datetime; /* "2026-12-16T10:20:30Z", or "" */
  uint8_t guid[16];
  uint16_t size_data;
  const uint8_t *data;
  int has_value;        /* A measurement whose value could be read */
  double value;
  uint8_t unit;
  uint8_t sensor_index;
  uint8_t index;
  uint8_t zone;
  uint8_t subzone;
  const char *row;      /* The name of the row */
  const void *internal; /* The driver's: do not use */
} vscpl2drv_dm_event_t;

/* What the library can do */
typedef struct {
  uint16_t version; /* VSCPL2DRV_DM_ACTION_VERSION */
  void *context;    /* Pass to the functions below */

  /* Send an event: a VSCP event string (head,class,type,obid,datetime,
     timestamp,GUID,data...) or JSON ({"class":20,"type":3,"data":[0,1,2]}).
     An empty or "-" GUID is the driver's. Returns 0 on success. Can also be
     called later, from any thread, until the driver is closed. */
  int (*send)(void *context, const char *event);

  /* Write to the driver's log */
  void (*log)(void *context, int level, const char *text);

  /* Enable (1) or disable (0) a row. Returns 0 on success. */
  int (*enable_row)(void *context, const char *row, int enable);

  /* The event as JSON, made when it is asked for (it takes a few
     microseconds). Valid during the call. */
  const char *(*event_json)(const vscpl2drv_dm_event_t *event);
} vscpl2drv_dm_host_t;

/* The function a row calls */
typedef int (*vscpl2drv_dm_action_fn)(const vscpl2drv_dm_event_t *event,
                                      const char *argument,
                                      const vscpl2drv_dm_host_t *host);

#ifdef __cplusplus
}
#endif

#endif
