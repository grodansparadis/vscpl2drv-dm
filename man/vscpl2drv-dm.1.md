% VSCPL2DRV-DM(1) VSCP Level II driver
% Åke Hedman, Grodans Paradis AB
% December 2026

# NAME

vscpl2drv-dm - a very fast decision matrix for VSCP Level II events

# SYNOPSIS

**libvscpl2drv-dm.so** (Linux), **vscpl2drv-dm.dll** (Windows), **libvscpl2drv-dm.dylib** (macOS)

A VSCP Level II driver. It is loaded by the VSCP daemon (**vscpd**(8)) or any other program that uses the VSCP Level II driver API, and is configured with the JSON configuration file described below.

# DESCRIPTION

The driver is a **decision matrix**: a list of **rows**. Each event from the host is checked against the rows, in order, and each row that matches **fires**: it runs its **action** with its **argument**, a UTF-8 text.

* A row can match on every part of an event: class and type (numbers, ranges, lists), priority, other head bits, the GUID with a mask, the obid, the data size and any data byte (with masks and comparisons), and for measurements of any class and coding the sensor index, unit, index, zone, subzone and the value (with hysteresis). A row can be limited to times of day, weekdays and dates, and to fire at most so often.
* The actions are **send-event** (send an event, with fields from the event that made the row fire), **log**, **program** (run a program), **library** (call a function in a shared library) and **script** (run JavaScript, with the built-in JerryScript engine).
* Rows can be listed, enabled, disabled and read again from the configuration with CLASS2.HLO commands.

The full manual: <https://grodansparadis.github.io/vscpl2drv-dm/>

# CONFIGURATION

```json
{
  "debug" : false,
  "hlo" : true,
  "match-own-events" : false,
  "max-queue-size" : 100000,
  "script-timeout" : "100ms",
  "script-queue" : 1000,
  "program-threads" : 2,
  "program-timeout" : "60s",
  "program-queue" : 1000,
  "logging" : { ... },
  "scripts" : [ { "name" : "frost-guard", "file" : "/etc/vscp/vscpl2drv-dm/frost-guard.js" } ],
  "rows" : [ ... ]
}
```

A sample is installed as */usr/share/vscpl2drv-dm/dm.json*.

## Rows

| Key | Matches |
|-----|---------|
| `class`, `type` | `10`, `"60-64"`, `[10, "60-64", 1060]` or `"*"` |
| `priority` | `2` or `"0-2"` |
| `head-mask`, `head` | head bits |
| `guid`, `guid-mask` | the GUID, or part of it |
| `obid` | the obid |
| `size-min`, `size-max` | the number of data bytes |
| `data` | `[ 1, null, { "index" : 2, "mask" : "0xF0", "op" : ">=", "value" : "0x20" } ]`; op is `==`, `!=`, `<`, `<=`, `>`, `>=` or `&` |
| `measurement` | `{ "sensor-index" : 0, "unit" : 1, "index", "zone", "subzone", "value" : { "op" : ">", "value" : 25, "hysteresis" : 1 } }` |
| `time` | `{ "from" : "22:00", "to" : "06:00", "weekdays" : "mon-fri", "date-from" : "2026-12-01", "date-to" : "2026-12-31" }` |
| `min-interval` | fire at most this often (`"10s"`) |
| `stop` | no more rows are checked when this one fires |
| `enable` | `false`: the row does nothing |
| `name` | the row's name |
| `action`, `argument` | what the row does |

## Actions

**send-event**: the argument is a VSCP event string, `head,class,type,obid,datetime,timestamp,GUID,data...` (empty fields get the time now and the driver's GUID), or JSON, `{ "class" : 30, "type" : 5, "data" : [ 0, 1, 2 ] }`. `{{event}}` sends the event on as it is.

**log**: the argument is written to the log.

**program**: the argument is a command line (no shell). The event is also in the environment: `VSCP_ROW`, `VSCP_EVENT`, `VSCP_EVENT_JSON`, `VSCP_CLASS`, `VSCP_TYPE`, `VSCP_GUID`, `VSCP_DRIVER_GUID`, and `VSCP_VALUE`, `VSCP_UNIT`, `VSCP_SENSOR_INDEX` for measurements.

**library**: `path;function` or `path;function;text`. The function is `int function(const vscpl2drv_dm_event_t *event, const char *argument, const vscpl2drv_dm_host_t *host)`, see *vscpl2drv-dm-action.h*. It runs in the matching thread: it must return quickly.

**script**: the name of a stored script, optionally followed by `;text`, or JavaScript code. A script has `event`, `vscp.argument`, `vscp.row`, `vscp.guid`, `vscp.state` (kept between runs), `vscp.send(event)`, `vscp.log(...)`, `vscp.debug/info/warn/error(...)` and `vscp.enableRow(name, enable)`.

## Fields

Arguments can hold `{{class}}`, `{{type}}`, `{{priority}}`, `{{head}}`, `{{obid}}`, `{{guid}}`, `{{nickname}}`, `{{data}}`, `{{data-hex}}`, `{{data[n]}}`, `{{sizedata}}`, `{{datetime}}`, `{{timestamp}}`, `{{value}}`, `{{unit}}`, `{{sensor-index}}`, `{{index}}`, `{{zone}}`, `{{subzone}}`, `{{measurement-type}}`, `{{event}}`, `{{json}}`, `{{row}}`, `{{driver-guid}}`, `{{now}}` and `{{unixtime}}`.

# HLO

CLASS2.HLO command (type 1) to the driver's GUID: bytes 0-15 the driver's GUID, byte 16 0x20, then JSON: `{ "op" : "help" }`, `rows` (`first`), `row`, `enable`, `disable` (`name`), `stats`, `reset-stats`, `reload`. The answer is a CLASS2.HLO response (type 2).

# FILES

*/var/lib/vscp/drivers/level2/libvscpl2drv-dm.so*
:   The driver (Linux).

*/usr/share/vscpl2drv-dm/dm.json*, */usr/share/vscpl2drv-dm/frost-guard.js*
:   A sample configuration and the script it uses.

*/usr/include/vscpl2drv-dm-action.h*
:   The interface of library actions.

*/var/log/vscp/vscpl2drv-dm.log*
:   The log file of the sample configuration.

# SEE ALSO

**vscpd**(8), **vscpl2drv-variable**(1), **vscpl2drv-table**(1). The manual: https://grodansparadis.github.io/vscpl2drv-dm/

The source code: <https://github.com/grodansparadis/vscpl2drv-dm>
