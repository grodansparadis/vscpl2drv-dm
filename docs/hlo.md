# HLO commands

The driver answers JSON commands sent as CLASS2.HLO events, as the other VSCP drivers do: rows can be listed, enabled and disabled, the statistics read and the configuration read again without restarting the daemon. Set `"hlo" : false` to turn it off.

A command is a CLASS2.HLO, Command (type 1) event with

* bytes 0-15: the driver's GUID,
* byte 16: `0x20` (JSON, not encrypted),
* then the command: `{ "op" : "stats" }`.

The answer is a CLASS2.HLO, Response (type 2) event from the driver, with the GUID of the node that asked in bytes 0-15, `0x20`, and the answer: `{ "op" : "stats", "result" : "ok", ... }` or `{ "result" : "error", "error" : "..." }`. An answer is at most 495 bytes.

| Command | Description |
|---------|-------------|
| `{ "op" : "help" }` | The commands. |
| `{ "op" : "rows" }` | The rows: `count`, and for as many as fit `name`, `enable` and `fired`. If not all fit, `next` says where to go on: `{ "op" : "rows", "first" : 10 }`. |
| `{ "op" : "row", "name" : "frost" }` | A row: `enable`, `action`, `matches` (all conditions met), `fired` (the action ran), `errors` and `last-fired` (seconds since 1970). |
| `{ "op" : "enable", "name" : "frost" }` | Enable a row. |
| `{ "op" : "disable", "name" : "frost" }` | Disable a row. |
| `{ "op" : "stats" }` | `events` checked, `fired`, events `sent`, `match-us-mean` and `match-us-max` (the time to match an event and run the actions that run at once, in µs), `script-runs`, `script-errors`, `programs-started`, `program-errors`, `uptime` (s). |
| `{ "op" : "reset-stats" }` | Set the counters to zero. |
| `{ "op" : "reload" }` | Read the configuration file again: new rows and scripts are used at once. If anything in it is wrong nothing changes, and the answer says why. Rows keep their counters. The logging and the other settings stay as they were. |

Enabling and disabling is not saved: when the driver starts again, `enable` in the configuration is used.

With the VSCP daemon's TCP/IP interface (port 9598) the command is sent with `send`. This Python prints the line to send:

```python
import json

DRIVER = "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:03"   # The driver's GUID
cmd = {"op": "disable", "name": "night-alarm"}

data = bytes.fromhex(DRIVER.replace(":", "")) + b"\x20" + json.dumps(cmd).encode()
print("send 0,1028,1,0,,0,-," + ",".join(str(b) for b in data))
```

The answer comes to the client as a CLASS2.HLO event (`retr` or `rcvloop`): the JSON is the data after the first 17 bytes.

[filename](./bottom-copyright.md ':include')
