# Changes in vscpl2drv-dm

Every change that goes into a release is listed here, newest release first.
Add each change under **Unreleased** when it is made. When a release is
tagged, rename **Unreleased** to the version and date, and start a new
**Unreleased** section above it.

## Unreleased

- Docs: link to the documentation at the top of the README
- vscp library b77097bc: VSCP event dates read from JSON and XML were one month late, and the legacy JSON key `vscpObId` is read
- Docs: install with apt from the VSCP apt repository, https://apt.vscp.org

## v2026.12.5-alpha - 2026-12-16

First release (alpha), for Linux, the Raspberry Pi (32-bit and 64-bit), Windows and macOS.

- The driver, written new: a decision matrix for Level II events. Rows match on
  class and type (numbers, ranges, lists), priority, head bits, the GUID with a
  mask, obid, data size, data bytes (masks and comparisons), measurements of any
  class and coding (sensor index, unit, index, zone, subzone, the value with
  hysteresis), times of day, weekdays and dates; min-interval and stop.
- Actions: send-event (event strings or JSON, with fields from the event, or
  the event passed on), log, program (no shell, the event in the arguments and
  environment, a time-out), library (a C function in a shared library, see
  include/vscpl2drv-dm-action.h) and script (JavaScript with JerryScript 3.0,
  built in: vscp.send, vscp.log, vscp.state, vscp.enableRow, a time-out).
- HLO commands: help, rows, row, enable, disable, stats, reset-stats, reload.
- The standard driver layout: CMake with FetchContent (no other libraries),
  builds and tests for Linux, the Raspberry Pi (arm64, armhf), Windows and macOS
  in the CI, packages, a man page, a docsify manual on GitHub Pages with a PDF,
  and CI badges.
- Tests: test-dmcore (the matching, texts, scripts and programs) and test-dm
  (every action through the driver API), with speed figures.

- Replaced the external README logo with a locally included, attributed VSCP logo.
- The vscp submodule (vscp) points to the latest vscp master (d75d4f5c6)
- Fixed README (37d84d7)
- Added some initial info  to the README (900fbd6)
- Added submodule (9d67dc4)
- Initial commit (70265e0)

No release has been tagged yet.
