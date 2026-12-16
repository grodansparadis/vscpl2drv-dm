# vscpl2drv-dm

![VSCP logo](./images/logo_100.png)

* **Available for**: Linux (also the Raspberry Pi, 32-bit and 64-bit), Windows and macOS
* **Driver**: libvscpl2drv-dm.so (Linux), vscpl2drv-dm.dll (Windows), libvscpl2drv-dm.dylib (macOS)
* **Document version**: ${/var/document-version} (${/var/creation-time})

## Introduction

vscpl2drv-dm is a **decision matrix** for VSCP Level II events, as a driver of the VSCP daemon (or of any program that uses the Level II driver API). It brings back the decision matrix the daemon had before version 14.0.0, made much faster and with more it can do.

The decision matrix is a list of **rows**. Each event is checked against the rows, and each row that matches runs its **action**.

* A row can match on **every part of an event**: the class and type (numbers, ranges and lists), the priority and the other bits of the head, the GUID (all of it, or a part with a mask, like the nickname), the obid, the number of data bytes and any data byte (with masks and comparisons). For measurements, of any class and data coding, also the sensor index, unit, index, zone, subzone and the value itself, with hysteresis. A row can be active only at some times of the day, on some weekdays or between two dates, and fire at most so often.
* An action is one of
  * **send-event**: send an event, with fields from the event that made the row fire (`{{value}}`, `{{guid}}`, `{{data[2]}}` ...), or pass the event on as it is,
  * **log**: write a line to the log,
  * **program**: run a program, with the event in its arguments and environment,
  * **library**: call a function in a shared library (.so, .dylib, .dll) of your own,
  * **script**: run a stored JavaScript ([JerryScript](https://jerryscript.net/), built in) that can log, keep state between runs, send events and enable and disable rows.
* Each action has a UTF-8 text, its **argument**.
* **Very fast**: an event is matched against the rows in well under a microsecond, also with a thousand rows, and an event a row sends is ready for the daemon some 15-30 µs after the event that made it fire came in (on a PC). Programs and scripts run in threads of their own, so the matching never waits for them. See [How fast it is](./speed.md).
* Rows can be listed, enabled and disabled, and the whole configuration read again without a restart, with **HLO** commands.

## Example

```json
{
  "rows" : [
    {
      "name" : "too-warm",
      "class" : 10, "type" : 6,
      "measurement" : { "sensor-index" : 0, "unit" : 1, "value" : { "op" : ">", "value" : 26, "hysteresis" : 1 } },
      "action" : "send-event",
      "argument" : "0,30,6,,,,-,0,1,2"
    },
    {
      "name" : "night-alarm",
      "class" : 1,
      "time" : { "from" : "22:00", "to" : "06:00" },
      "action" : "program",
      "argument" : "/usr/local/bin/notify-alarm \"{{guid}}\" {{type}}"
    }
  ]
}
```

When the temperature from sensor 0 goes above 26 °C, zone 1, subzone 2 is turned off (CLASS1.CONTROL, TurnOff), once, until it has been 25 °C or lower again. An alarm at night runs a program.

## Contents

* [Install the driver](./install.md)
* [Build the driver from source](./build.md)
* [Configure the driver](./configure.md)
* [Rows](./rows.md)
* [Actions](./actions.md)
* [JavaScript](./scripts.md)
* [Library actions](./library.md)
* [HLO commands](./hlo.md)
* [How fast it is](./speed.md)
* [FAQ](./faq.md)
* [Useful links](./links.md)
* [Document History](./history.md)

[filename](./bottom-copyright.md ':include')
