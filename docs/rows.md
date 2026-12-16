# Rows

The decision matrix is a list of **rows**. Each event from the host is checked against the rows, in order, and each row that matches **fires**: it runs its action. A row can match on every part of an event: the class, type, priority, the other bits of the head, the GUID (or a part of it, like the nickname), the obid, the size of the data, any data byte, and for measurements the sensor index, unit, index, zone, subzone and the value itself. It can also be limited to a time of day, weekdays and dates.

```json
"rows" : [
  {
    "name" : "too-warm",
    "class" : [ 10, 1060 ],
    "type" : 6,
    "measurement" : { "sensor-index" : 0, "unit" : 1,
                      "value" : { "op" : ">", "value" : 26, "hysteresis" : 1 } },
    "action" : "send-event",
    "argument" : "0,1,2,,,,-,0,2,{{nickname}}"
  }
]
```

A key that is left out matches everything: a row with no keys but the action fires for every event.

## What a row matches

| Key | Matches | Example |
|-----|---------|---------|
| `class` | The class: a number, a range, a list of them, or `"*"`. | `10`, `"60-64"`, `[10, "60-64", 1060]` |
| `type` | The type, written the same way. | `6`, `[3, 4]` |
| `priority` | The priority (0 highest - 7), or a range. | `"0-2"` |
| `head-mask`, `head` | The bits of the head set in `head-mask` must be as in `head`. | `"head-mask" : "0x8000", "head" : "0x8000"` (a dumb node) |
| `guid` | The GUID of the node that sent the event. | `"FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:12"` |
| `guid-mask` | Only the bytes set here are compared (default all). `00:...:00:FF` compares only the nickname. | `"00:00:00:00:00:00:00:00:00:00:00:00:00:00:00:FF"` |
| `obid` | The obid, the interface the event came from. | `3` |
| `size-min`, `size-max` | The number of data bytes. | `"size-min" : 3` |
| `data` | Conditions on data bytes, see below. | `[ null, 1, { "mask" : "0xF0", "value" : "0x20" } ]` |
| `measurement` | The event must be a measurement whose value can be read; conditions on it, see below. | `{ "sensor-index" : 0, "unit" : 1 }` |
| `time` | When the row is active, see below. | `{ "from" : "22:00", "to" : "06:00" }` |
| `enable` | `false`: the row does nothing until it is enabled (by HLO, a script or a library). | `true` |

Numbers can be written as JSON numbers or as text: `"0x20"`, `"0b0010"`, `"32"`.

### Data bytes

`data` is a list. A number matches the byte at that place, `null` (or `"*"`) matches any byte, and an object can say more:

| Key | Description | Default |
|-----|-------------|---------|
| `index` | The byte (0-511). The next plain number in the list is the byte after it. | the place in the list |
| `mask` | The byte is ANDed with this before it is compared. | `0xFF` |
| `op` | `==`, `!=`, `<`, `<=`, `>`, `>=`, or `&` (any of the bits in `value` set). | `==` |
| `value` | The value to compare with. | |

```json
"data" : [ 1, null, { "mask" : "0xF0", "value" : "0x20" }, { "index" : 5, "op" : ">=", "value" : 100 } ]
```

matches events whose byte 0 is 1, byte 1 is anything, the high nibble of byte 2 is 2 and byte 5 is at least 100. An event with too few data bytes does not match.

### Measurements

With `measurement` the row matches only measurement events whose value could be read: every measurement class (CLASS1.MEASUREMENT and its X1-X4 classes, MEASUREMENT64, MEASUREMENT32, the zone classes, CLASS1.DATA, CLASS2.MEASUREMENT_STR and MEASUREMENT_FLOAT, and the same classes sent as Level I over Level II) and every data coding.

| Key | Description |
|-----|-------------|
| `sensor-index` | The sensor index. |
| `unit` | The unit (for a temperature 0 is kelvin, 1 °C, 2 °F). |
| `index`, `zone`, `subzone` | For the zone classes. |
| `value` | A condition on the value: `{ "op" : ">", "value" : 25 }`. `op` is `==`, `!=`, `<`, `<=`, `>` or `>=`. |

The class and type are matched with `class` and `type` as for other events: a temperature is type 6.

**Hysteresis.** With `hysteresis` in `value` the row fires **once** when the condition becomes true, and not again until the value has gone back past the limit by the hysteresis:

```json
"value" : { "op" : ">", "value" : 26, "hysteresis" : 1 }
```

fires at the first value above 26, and again only after the value has been 25 or lower. Without `hysteresis` the row fires for every event whose value is above 26. `"hysteresis" : 0` fires each time the value goes from not above to above.

### Time

| Key | Description | Default |
|-----|-------------|---------|
| `from`, `to` | The time of day, local time, `"HH:MM"`. `to` is not included. A `to` before `from` goes over midnight: `"22:00"` - `"06:00"`. | the whole day |
| `weekdays` | `"mon-fri"`, `"sat,sun"`, `["mon", "wed"]`. | every day |
| `date-from`, `date-to` | `"2026-12-24"`: both days included. | always |

### Firing

| Key | Description | Default |
|-----|-------------|---------|
| `min-interval` | The row fires at most this often (`"10s"`, `"5m"`, `"1h"`, `"250ms"`). A match in between is counted, but does nothing. | `0` |
| `stop` | When this row fires, no more rows are checked for this event. | `false` |
| `name` | The row's name, used in the log, by HLO, scripts and libraries. | `row1`, `row2`, ... |
| `action` | What the row does: `send-event`, `log`, `program`, `library` or `script`. See [Actions](./actions.md). | |
| `argument` | The action's argument: a UTF-8 text. | `""` |

The driver's own events (events with the driver's GUID) are not checked against the rows, so a row that sends an event can not fire itself over and over. Set `"match-own-events" : true` to check them too.

## How rows are found

When an event comes, the driver finds the rows whose `class` and `type` can match it. It works this list out the first time it sees a class/type pair and keeps it, so for the next event of that class and type it only checks those rows: with 1000 rows, each event is checked against the few that are for its class and type. The other conditions are then checked in the order of the table above, the cheap ones first, and the measurement is decoded only if a row needs it (and only once for all rows).

See [How fast it is](./speed.md).

[filename](./bottom-copyright.md ':include')
