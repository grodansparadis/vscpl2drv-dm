# Configure the driver

## Adding the driver to the VSCP daemon

Add the driver to the level II driver section of the VSCP daemon configuration file (default */etc/vscp/vscpd.json*):

```json
"drivers" : {
  "level2" : [
    {
      "enable" : true,
      "name" : "dm",
      "path-driver" : "/var/lib/vscp/drivers/level2/libvscpl2drv-dm.so",
      "path-config" : "/etc/vscp/dm.json",
      "guid" : "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:03"
    }
  ]
}
```

| Option | Description |
|--------|-------------|
| `enable` | The driver is loaded if `true`. |
| `name` | A name of your choice for the driver instance. |
| `path-driver` | Path to the driver. |
| `path-config` | Path to the driver configuration file (described below). The JSON itself can also be given here, but then `reload` can not read it again. |
| `guid` | GUID of the driver instance. Events the rows send have it (unless they give another), HLO commands are sent to it, and events with it are not checked against the rows. |

Several instances can run at once, each with its own configuration and GUID: for example one with the rows of the heating and one for the alarms, so they can be reloaded one at a time.

## The configuration file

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
  "scripts" : [ ... ],
  "rows" : [ ... ]
}
```

| Option | Description | Default |
|--------|-------------|---------|
| `debug` | Log at the level `debug`: each row that fires is logged. | `false` |
| `hlo` | Answer [HLO commands](./hlo.md). | `true` |
| `match-own-events` | Also check events with the driver's own GUID against the rows. Take care: a row that sends an event it matches itself fires again and again. | `false` |
| `max-queue-size` | Max number of events waiting to be matched, and waiting for the host. More are dropped, with a warning in the log. | `100000` |
| `script-timeout` | A script run is stopped after this long (`"100ms"`, `"2s"`). | `100ms` |
| `script-queue` | Max number of script runs waiting. | `1000` |
| `program-threads` | Max number of programs running at once (1-64). | `2` |
| `program-timeout` | A program is stopped after this long. `0`: never. | `60s` |
| `program-queue` | Max number of programs waiting to be started. | `1000` |
| `scripts` | Stored JavaScript, see [JavaScript](./scripts.md). | none |
| `rows` | The decision matrix, see [Rows](./rows.md) and [Actions](./actions.md). | none |

Times are seconds, or a text like `"250ms"`, `"30s"`, `"5m"`, `"1h"`, `"1d"`.

A configuration with an error is not loaded: the driver does not start, and the log says which row and what is wrong. Check the log after a change, or use `reload` with HLO, which answers with the error and keeps the old rows.

### Logging

```json
"logging" : {
  "console-enable-log" : false,
  "console-log-level" : "info",
  "console-pattern" : "[vscpl2drv-dm %c] [%^%l%$] %v",
  "file-enable-log" : true,
  "file-log-level" : "info",
  "file-pattern" : "[vscpl2drv-dm %c] [%^%l%$] %v",
  "file-path" : "/var/log/vscp/vscpl2drv-dm.log",
  "file-max-size" : 5242880,
  "file-max-files" : 7
}
```

| Option | Description |
|--------|-------------|
| `console-enable-log` | Log to the console (standard output). |
| `console-log-level` | `off`, `critical`, `error`, `warn`, `info`, `debug` or `trace`. |
| `console-pattern` | [spdlog pattern](https://github.com/gabime/spdlog/wiki/3.-Custom-formatting) of the console lines. |
| `file-enable-log` | Log to a file. |
| `file-log-level` | Level of the file log. |
| `file-pattern` | Pattern of the file lines. |
| `file-path` | The log file. Its folder must exist. |
| `file-max-size` | Bytes in a log file before a new one is started. |
| `file-max-files` | Log files kept. |

The log is written by a thread of its own: `log` actions and log lines from scripts and libraries do not slow the matching down.

## A complete example

The sample configuration, installed with the driver (*/usr/share/vscpl2drv-dm/dm.json* on Linux), has a row of each kind:

```json
{
  "debug" : false,
  "hlo" : true,
  "match-own-events" : false,
  "max-queue-size" : 100000,
  "script-timeout" : "100ms",
  "program-threads" : 2,
  "program-timeout" : "60s",

  "logging" : {
    "console-enable-log" : false,
    "console-log-level" : "info",
    "file-enable-log" : true,
    "file-log-level" : "info",
    "file-path" : "/var/log/vscp/vscpl2drv-dm.log",
    "file-max-size" : 5242880,
    "file-max-files" : 7
  },

  "scripts" : [
    {
      "name" : "frost-guard",
      "file" : "/etc/vscp/vscpl2drv-dm/frost-guard.js"
    },
    {
      "name" : "count",
      "code" : [
        "vscp.state.n = (vscp.state.n || 0) + 1;",
        "if (vscp.state.n % 100 === 0) { vscp.log(vscp.row, 'has fired', vscp.state.n, 'times'); }"
      ]
    }
  ],

  "rows" : [
    {
      "name" : "hall-light-on",
      "class" : 20,
      "type" : 3,
      "guid" : "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:12",
      "data" : [ null, 1 ],
      "action" : "send-event",
      "argument" : "0,30,5,,,,-,0,1,0"
    },
    {
      "name" : "too-warm",
      "class" : [ 10, 1060 ],
      "type" : 6,
      "measurement" : { "sensor-index" : 0, "unit" : 1, "value" : { "op" : ">", "value" : 26, "hysteresis" : 1 } },
      "action" : "send-event",
      "argument" : "{ \"class\" : 1, \"type\" : 2, \"priority\" : 2, \"data\" : [ 0, 2, {{nickname}} ] }"
    },
    {
      "name" : "frost",
      "class" : 10,
      "type" : 6,
      "measurement" : { "value" : { "op" : "<", "value" : 0 } },
      "min-interval" : "15m",
      "action" : "script",
      "argument" : "frost-guard;{{value}}"
    },
    {
      "name" : "night-alarm",
      "class" : 1,
      "time" : { "from" : "22:00", "to" : "06:00", "weekdays" : "mon-sun" },
      "action" : "program",
      "argument" : "/usr/local/bin/notify-alarm \"{{guid}}\" {{type}}"
    },
    {
      "name" : "log-alarms",
      "class" : 1,
      "action" : "log",
      "argument" : "alarm {{type}} from {{guid}}: {{data}}"
    },
    {
      "name" : "count-buttons",
      "enable" : false,
      "class" : 20,
      "type" : [ 3, 4 ],
      "action" : "script",
      "argument" : "count"
    }
  ]
}
```

and the script it uses, *frost-guard.js*:

```js
// frost-guard.js
//
// A stored script of vscpl2drv-dm: a temperature below zero turns the
// frost heater on (CLASS1.CONTROL, TurnOn, zone 1, subzone 2) and tells
// everyone how cold it is.
//
// vscp.argument is the temperature ({{value}} in the row's argument).

var t = Number(vscp.argument);

vscp.send({ class : 30, type : 5, data : [ 0, 1, 2 ] });
vscp.warn('Frost: ' + t + ' degrees at ' + event.guid + ', the heater is turned on');

// Remember the coldest value since the driver started
if (vscp.state.coldest === undefined || t < vscp.state.coldest) {
  vscp.state.coldest = t;
  vscp.info('The coldest so far: ' + t);
}
```

[filename](./bottom-copyright.md ':include')
