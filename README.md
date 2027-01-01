# vscpl2drv-dm

![License](https://img.shields.io/badge/license-MIT-blue.svg)
[![Linux](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-linux.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-linux.yml?query=branch%3Amaster+is%3Asuccess)
[![Raspberry Pi arm64](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-raspberry-pi-arm64.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-raspberry-pi-arm64.yml?query=branch%3Amaster+is%3Asuccess)
[![Raspberry Pi armhf](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-raspberry-pi-armhf.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-raspberry-pi-armhf.yml?query=branch%3Amaster+is%3Asuccess)
[![Windows](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-windows.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-windows.yml?query=branch%3Amaster+is%3Asuccess)
[![macOS](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-macos.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/build-macos.yml?query=branch%3Amaster+is%3Asuccess)
[![PDF manual](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/docs-pdf.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-dm/actions/workflows/docs-pdf.yml?query=branch%3Amaster+is%3Asuccess)
[![Project Status: Active](https://www.repostatus.org/badges/latest/active.svg)](https://www.repostatus.org/#active)


<img src="./logo.png" width="100">

**Documentation:** <https://grodansparadis.github.io/vscpl2drv-dm/>

  * **Available for**: Linux (also the Raspberry Pi, 32-bit and 64-bit), Windows and macOS
  * **Driver**: libvscpl2drv-dm.so (Linux), vscpl2drv-dm.dll (Windows), libvscpl2drv-dm.dylib (macOS)

A very fast **decision matrix** for VSCP Level II events, as a driver of the [VSCP daemon](https://github.com/grodansparadis/vscp) or of any program that uses the VSCP Level II driver API. It brings back the decision matrix the daemon had before version 14.0.0, made much faster and with more it can do.

The decision matrix is a list of **rows**. Each event is checked against the rows, and each row that matches runs its **action**, with its **argument** (a UTF-8 text):

* A row can match on **every part of an event**: class and type (numbers, ranges and lists), the priority and other head bits, the GUID (or a part of it with a mask, like the nickname), the obid, the number of data bytes and any data byte (with masks and comparisons). For measurements of any class and coding also the sensor index, unit, index, zone, subzone and the value, with hysteresis. Rows can be limited to times of day, weekdays and dates, and to fire at most so often.
* The actions:
  * **send-event** sends an event, with fields from the event that made the row fire (`{{value}}`, `{{guid}}`, `{{data[2]}}` ...), or passes the event on,
  * **log** writes to the log,
  * **program** runs a program, with the event in its arguments and environment,
  * **library** calls a function in a shared library (.so, .dylib, .dll) of your own,
  * **script** runs a stored JavaScript ([JerryScript](https://jerryscript.net/), built in) that can log, keep state, send events and enable and disable rows.
* **Very fast**: an event is matched against the rows in well under a microsecond, also with a thousand rows; one to two million events a second are checked, and the event a row sends is ready some 15-30 µs after the event that made it fire came in (on a PC). Programs and scripts run in threads of their own, so the matching never waits. The manual shows where the time goes and how to work out the response time of your own rows.
* Rows can be listed, enabled and disabled, and the configuration read again without a restart, with **HLO** commands.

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
      "name" : "frost",
      "class" : 10, "type" : 6,
      "measurement" : { "value" : { "op" : "<", "value" : 0 } },
      "min-interval" : "15m",
      "action" : "script",
      "argument" : "vscp.send({ class : 30, type : 5, data : [ 0, 1, 3 ] }); vscp.warn('Frost:', event.measurement.value);"
    }
  ]
}
```

Above 26 °C zone 1, subzone 2 is turned off (once, until it has been 25 °C or lower again). Below zero, a script turns subzone 3 on and logs a warning, at most every 15 minutes.

A complete sample is in [resources/linux/dm.json](resources/linux/dm.json).

## Documentation

The manual is at <https://grodansparadis.github.io/vscpl2drv-dm> and [as a PDF](https://github.com/grodansparadis/vscpl2drv-dm/releases/download/docs-latest/vscpl2drv-dm.pdf). The sources are in the [docs](./docs) folder.

## Install

Download the package for your system from the [releases](https://github.com/grodansparadis/vscpl2drv-dm/releases): Debian packages for 64-bit and 32-bit Raspberry Pi OS (arm64, armhf) and PCs (amd64), a ZIP for Windows and a tar.gz for macOS. On Debian, Ubuntu and Raspberry Pi OS:

```bash
sudo apt install ./vscpl2drv-dm_x.y.z_arm64.deb
```

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build
```

CMake fetches everything that is needed (JerryScript, spdlog, nlohmann/json and the VSCP headers): no other library. See [docs/build.md](./docs/build.md) for Windows, macOS and cross-compiling for the Raspberry Pi.

## Other sources of information

  * The VSCP site - https://www.vscp.org
  * The VSCP document site - https://docs.vscp.org/
  * VSCP discussions - https://github.com/grodansparadis/vscp/discussions

## License

The driver code is released under the [MIT license](./LICENSE). The documentation is licensed under Creative Commons BY 4.0. JerryScript is released under the Apache License 2.0.

Copyright (C) 2000-2027 Ake Hedman, the VSCP Project - MIT license.
