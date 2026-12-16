# Library actions

A row with `"action" : "library"` calls a function in a shared library: a `.so` on Linux, a `.dylib` on macOS, a `.dll` on Windows. It is the fastest way to run code of your own: the call is made in the thread that matches the events, with no queue in between, and costs some 0.3 µs more than the function itself.

```json
{ "name" : "to-plc", "class" : 10, "type" : 6, "action" : "library",
  "argument" : "/usr/local/lib/libmyactions.so;on_temperature;zone {{zone}}" }
```

The argument is the path, the name of the function and, after a second `;`, a text with fields that the function gets. The library is loaded and the function is found when the driver starts: if either fails, the driver does not start, and the log says why.

## The function

The interface is in [vscpl2drv-dm-action.h](https://github.com/grodansparadis/vscpl2drv-dm/blob/master/include/vscpl2drv-dm-action.h), installed with the driver (in */usr/include* on Linux):

```c
int function(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host);
```

* `event`: the event, with the class, type, priority, GUID, data, and for measurements the value, unit, sensor index, index, zone and subzone (`has_value` is 1). `event->row` is the row's name.
* `argument`: the text after the second `;`, with the fields filled in (`""` if there is none).
* `host->send(host->context, event)`: send an event, as a VSCP event string or JSON (as in [send-event](./actions.md#send-event)). Returns 0 on success.
* `host->log(host->context, level, text)`: write to the driver's log (`VSCPL2DRV_DM_LOG_DEBUG`, `_INFO`, `_WARN`, `_ERROR`).
* `host->enable_row(host->context, row, enable)`: enable or disable a row.
* `host->event_json(event)`: the event as JSON (as in [Fields](./actions.md#fields)). It is made when it is asked for: it takes a few microseconds.

Return 0. Any other value is counted as an error of the row and logged.

The pointers are only valid during the call. `host->context` stays valid until the driver is closed, and `send` can be called from any thread: a function that starts slow work in a thread of its own can send the result from there.

**Return quickly.** The function runs in the thread that matches the events: while it runs, no other event is matched. Use a thread of your own for anything that can take more than a millisecond, or use a `program` or `script` action.

## An example

```c
/* myactions.c: gcc -shared -fPIC -O2 -o libmyactions.so myactions.c */
#include <stdio.h>
#include <vscpl2drv-dm-action.h>

VSCPL2DRV_DM_ACTION_EXPORT int
on_temperature(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host)
{
  char text[200];
  if (!event->has_value) {
    return 1;
  }
  snprintf(text, sizeof(text), "%s: %.1f degrees from node %d", argument, event->value, event->guid[15]);
  host->log(host->context, VSCPL2DRV_DM_LOG_INFO, text);

  /* Too warm: CLASS1.CONTROL, TurnOff (6), zone 1, subzone 2 */
  if (event->value > 26) {
    return host->send(host->context, "{\"class\":30,\"type\":6,\"data\":[0,1,2]}");
  }
  return 0;
}
```

On Windows, build it as a DLL with the same compiler as the driver or any other C compiler: the interface is plain C. `VSCPL2DRV_DM_ACTION_EXPORT` exports the function on all systems.

The driver's test library, [tests/test-action.c](https://github.com/grodansparadis/vscpl2drv-dm/blob/master/tests/test-action.c), has more examples.

[filename](./bottom-copyright.md ':include')
