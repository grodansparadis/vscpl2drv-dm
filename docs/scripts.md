# JavaScript

A row with `"action" : "script"` runs JavaScript. The driver has [JerryScript](https://jerryscript.net/) 3.0 built in, a small JavaScript engine (ECMAScript 5.1 and most of ES2015 and later: `let`, `const`, arrow functions, classes, `Map`, `JSON`, `Math`, `Date` ...). Nothing has to be installed.

Scripts are stored in the configuration, in `scripts`, with their code or a file:

```json
"scripts" : [
  { "name" : "frost-guard", "file" : "/etc/vscp/vscpl2drv-dm/frost-guard.js" },
  { "name" : "count", "code" : [
      "vscp.state.n = (vscp.state.n || 0) + 1;",
      "if (vscp.state.n % 100 === 0) { vscp.log(vscp.row, 'has fired', vscp.state.n, 'times'); }"
  ] }
]
```

`code` is a text, or a list of lines. A row runs a stored script by its name, optionally with a text after `;` (with fields):

```json
{ "name" : "frost", "class" : 10, "type" : 6,
  "measurement" : { "value" : { "op" : "<", "value" : 0 } },
  "action" : "script", "argument" : "frost-guard;{{value}}" }
```

or has the code itself, if the argument is not the name of a stored script:

```json
{ "name" : "echo", "class" : 20, "action" : "script", "argument" : "vscp.send({ class : 20, type : 4, data : event.data })" }
```

All scripts are compiled when the driver starts: a script with a syntax error stops the driver from starting, with the line in the log.

## What a script has

| Name | Description |
|------|-------------|
| `event` | The event that made the row fire, an object (also `vscp.event`). See below. |
| `vscp.argument` | The text after `;` in the row's argument, with the fields filled in. |
| `vscp.row` | The row's name. |
| `vscp.guid` | The driver's GUID. |
| `vscp.state` | An object of the script's own, kept between runs: count, remember the last value ... |
| `vscp.send(event)` | Send an event: an object `{ class : 30, type : 5, data : [ 0, 1, 2 ] }` (with `priority`, `guid`, `obid`, `head` if wanted) or a VSCP event string `"0,30,5,,,,-,0,1,2"`. Without a GUID the event is sent with the driver's. Returns `true`, or `false` if the event is bad (and the reason is logged). |
| `vscp.log(...)`, `vscp.info(...)` | Write to the driver's log at the level `info`. Several arguments are joined with spaces; objects are written as JSON. |
| `vscp.debug(...)`, `vscp.warn(...)`, `vscp.error(...)` | The same, at the levels `debug`, `warning` and `error`. |
| `console.log(...)` and friends | The same as `vscp.log`, for code written for other engines. |
| `vscp.enableRow(name, enable)` | Enable (`true`) or disable (`false`) a row. Returns `false` if there is no such row. |

`event`:

```js
{
  head : 96, priority : 3, obid : 0,
  datetime : "2026-12-16T10:20:30Z", timestamp : 1234567,
  class : 10, type : 6,
  guid : "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:12",
  data : [ 168, 65, 172, 0, 0 ],
  measurement : { value : 21.5, unit : 1, "sensor-index" : 0, type : 6 }   // measurements only
}
```

## How scripts run

* All scripts run in one thread of their own, one at a time, in the order their rows fired. The matching does not wait for them: a row puts the run in a queue (`script-queue` runs, default 1000) and goes on. If the queue is full the run is skipped and counted as an error of the row.
* All scripts share one JavaScript world (one global object): a global variable set by one script is seen by the others. Use `vscp.state` for what belongs to one script.
* A run that takes longer than `script-timeout` (default 100 ms) is stopped, and logged. The next run starts as usual.
* An exception is logged with the script's name and the row.
* Each driver instance has its own JavaScript world of 1 MB (set at build time with `-DDM_JS_HEAP_KB=`).
* A run takes about 20 µs on a PC (see [How fast it is](./speed.md)): JavaScript is the slowest of the fast actions, but a script can do anything.

## Examples

Turn a light on at movement, and off when there has been no movement for ten minutes. The scripts share the object `light` (all scripts have the same globals). A node that sends a heartbeat each minute runs the check.

```json
"scripts" : [
  { "name" : "movement", "code" : [
      "globalThis.light = globalThis.light || { on : false };",
      "light.last = Date.now();",
      "if (!light.on) { light.on = true; vscp.send('0,30,5,,,,-,0,1,1'); }"
  ] },
  { "name" : "light-timer", "code" : [
      "if (globalThis.light && light.on && Date.now() - light.last > 10 * 60 * 1000) {",
      "  light.on = false;",
      "  vscp.send('0,30,6,,,,-,0,1,1');",
      "}"
  ] }
],
"rows" : [
  { "name" : "movement", "class" : 2, "type" : 1, "action" : "script", "argument" : "movement" },
  { "name" : "each-minute", "class" : 20, "type" : 9, "guid" : "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:01",
    "action" : "script", "argument" : "light-timer" }
]
```

(CLASS1.SECURITY, Motion detect, turns zone 1, subzone 1 on with CLASS1.CONTROL, TurnOn; the heartbeat is CLASS1.INFORMATION, Node Heartbeat.)

Send a mean of the last ten values of a sensor as a CLASS2.MEASUREMENT_STR (1040):

```js
var s = vscp.state;
s.values = s.values || [];
s.values.push(event.measurement.value);
if (s.values.length > 10) { s.values.shift(); }
var mean = s.values.reduce(function (a, b) { return a + b; }, 0) / s.values.length;
var text = mean.toFixed(2);
var data = [ 1, 0, 0, event.measurement.unit ];
for (var i = 0; i < text.length; i++) { data.push(text.charCodeAt(i)); }
vscp.send({ class : 1040, type : event.type, data : data });
```

[filename](./bottom-copyright.md ':include')
