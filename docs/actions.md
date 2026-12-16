# Actions

Each row has an **action** and an **argument**, a UTF-8 text. The argument can hold fields like `{{value}}` that are filled in from the event that made the row fire.

| Action | The argument | Runs |
|--------|--------------|------|
| `send-event` | The event to send, as a VSCP event string or as JSON. | at once, in the matching thread |
| `log` | The text to write to the log. | at once, in the matching thread |
| `program` | The command line of a program. | in a program thread |
| `library` | `"path;function"` or `"path;function;text"`: a function in a shared library (.so, .dylib, .dll). See [Library actions](./library.md). | at once, in the matching thread |
| `script` | The name of a stored JavaScript, optionally followed by `;text`, or JavaScript code. See [JavaScript](./scripts.md). | in the script thread |

More internal actions will come. The matching never waits for a program or a script: they are put in a queue and run in threads of their own.

## send-event

The argument is a VSCP event string:

```
head,class,type,obid,datetime,timestamp,GUID,data1,data2,...
```

```json
"argument" : "0,30,5,,,,-,0,1,2"
```

sends CLASS1.CONTROL, TurnOn (5), to zone 1, subzone 2. Fields that are left empty get a value: the date and time are now, the timestamp is now, and an empty or `-` GUID is the driver's GUID. Data bytes can be written as `12` or `0x0C`. The priority is in the head: `0x60` (96) is priority 3.

Or as JSON, often easier to read:

```json
"argument" : "{ \"class\" : 30, \"type\" : 5, \"priority\" : 2, \"data\" : [ 0, 1, 2 ] }"
```

with the keys `class`, `type`, `data` (a list, or a text like `"0,1,0x02"`), `priority`, `head`, `obid`, `guid` and `datetime`.

`"{{event}}"` sends the event that made the row fire on as it came, with its own GUID: use it to pass events from one interface to another (with `obid`) or to repeat them.

An argument without fields is read once, when the driver starts: a bad event stops the driver from starting. An argument with fields is read each time the row fires: a bad event is counted as an error of the row, and logged.

## log

```json
{ "name" : "log-alarms", "class" : 1, "action" : "log", "argument" : "alarm {{type}} from {{guid}}: {{data}}" }
```

writes `[log-alarms] alarm 2 from FF:FF:...:12: 0,1,2` to the log, at the level `info`.

## program

The argument is the command line of a program. It is split into the program and its arguments at spaces; `"..."` and `'...'` keep spaces in one argument. No shell is used: to use one, run it, like `sh -c '...'` or `cmd /c "..."`. Each argument can have fields, and stays one argument whatever the field holds.

```json
"argument" : "/usr/local/bin/notify-alarm \"{{guid}}\" {{type}}"
```

The program also gets the event in its environment:

| Variable | Value |
|----------|-------|
| `VSCP_ROW` | The row's name |
| `VSCP_EVENT` | The event as a VSCP event string |
| `VSCP_EVENT_JSON` | The event as JSON |
| `VSCP_CLASS`, `VSCP_TYPE` | The class and type |
| `VSCP_GUID` | The GUID of the node that sent it |
| `VSCP_DRIVER_GUID` | The driver's GUID |
| `VSCP_VALUE`, `VSCP_UNIT`, `VSCP_SENSOR_INDEX` | For measurements |

Programs run in `program-threads` threads (default 2): that many can run at once, and the others wait in a queue of `program-queue` (default 1000). A program that runs longer than `program-timeout` (default 60 s) is stopped (on Linux and macOS with the programs it started). Its output is thrown away; a program that ends with an exit code other than 0, or can not be started, is logged as a warning.

Starting a program takes about a millisecond on a PC: use `send-event`, `library` or `script` for what must be fast, and programs for what the other actions can not do.

## Fields

| Field | Value |
|-------|-------|
| `{{class}}`, `{{type}}` | The class and type |
| `{{priority}}`, `{{head}}`, `{{obid}}` | The priority (0-7), the head, the obid |
| `{{guid}}` | The GUID, `FF:FF:...` |
| `{{nickname}}` | The last byte of the GUID |
| `{{data}}` | The data bytes, `1,2,3` |
| `{{data-hex}}` | The data bytes, `0x01,0x02,0x03` |
| `{{data[n]}}` | Data byte n (0-511), or nothing if there is no such byte |
| `{{sizedata}}` | The number of data bytes |
| `{{datetime}}`, `{{timestamp}}` | The event's date and time (`2026-12-16T10:20:30Z`) and timestamp |
| `{{value}}` | A measurement's value (nothing if it is not a measurement) |
| `{{unit}}`, `{{sensor-index}}`, `{{index}}`, `{{zone}}`, `{{subzone}}` | A measurement's unit, sensor index, index, zone and subzone |
| `{{measurement-type}}` | A measurement's type (the X1-X4 classes add 256-1024) |
| `{{event}}` | The event as a VSCP event string |
| `{{json}}` | The event as JSON |
| `{{row}}` | The row's name |
| `{{driver-guid}}` | The driver's GUID |
| `{{now}}`, `{{unixtime}}` | The time now, `2026-12-16T10:20:30Z`, and as seconds since 1970 |

An unknown field stops the driver from starting, with the row and the field in the log.

The event as JSON (`{{json}}`, `VSCP_EVENT_JSON`, `event` in scripts):

```json
{
  "head" : 96, "priority" : 3, "obid" : 0,
  "datetime" : "2026-12-16T10:20:30Z", "timestamp" : 1234567,
  "class" : 10, "type" : 6,
  "guid" : "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:12",
  "data" : [ 168, 65, 172, 0, 0 ],
  "measurement" : { "value" : 21.5, "unit" : 1, "sensor-index" : 0, "type" : 6 }
}
```

`measurement` is there only for measurements, with `index`, `zone` and `subzone` for the zone classes.

[filename](./bottom-copyright.md ':include')
