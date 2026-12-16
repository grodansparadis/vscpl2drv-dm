# FAQ

## Is the configuration of the old decision matrix read?

No. The decision matrix of the VSCP daemon before 14.0.0 was XML, with other names for most things. The rows here can do all it could (filters with masks on class, type, priority and GUID, time windows, actions that send events, run programs and log) and more: a row in the old format is easy to write as a row here.

## A row does not fire

* Set `"debug" : true`: each row that fires is logged.
* Ask the row with HLO, `{ "op" : "row", "name" : "..." }`: if `matches` grows but `fired` does not, `min-interval` or a hysteresis holds it back. If `matches` does not grow, a condition does not hold.
* Remove the conditions one at a time.
* Events with the driver's own GUID are not checked: a row does not fire for an event the driver itself sent (see `match-own-events`).
* A disabled row (`"enable" : false`, or disabled by HLO, a script or a library) does nothing.
* With `measurement`, the event must be a measurement whose value can be read.
* `time` is the local time of the computer the daemon runs on.

## A row fires too often

Use `min-interval` to fire at most so often, or `hysteresis` to fire once when a value passes a limit. `stop` keeps the rows after it from firing for the same event.

## Can rows send events to each other?

Not directly: the events a row sends go to the daemon, and the daemon does not give a driver back its own events. Use a script (scripts share their globals and can enable and disable rows), or a second driver instance with another GUID that gets the events of the first.

## What happens when there are too many events?

Events wait in a queue of `max-queue-size` (100 000). The driver checks one to two million events a second against its rows on a PC, much more than a VSCP system sends, so the queue only fills if a library function is slow. Scripts and programs have queues of their own: when they are full the run is skipped and counted as an error of the row.

## Is it safe to run programs from it?

The programs run as the user the daemon runs as, with the arguments in the configuration. Fields from the event only go into the arguments as text: no shell sees them unless the command runs one (`sh -c '...'`). Then a field is part of what the shell runs: quote it, and do not put fields from nodes you do not trust in a shell command.

## Can a script do anything harmful?

A script can only use what the driver gives it (`vscp.send`, `vscp.log`, `vscp.enableRow`): JerryScript as it is built here can not read files, start programs or use the network. A script that runs too long is stopped after `script-timeout`.

A library action runs code of its own in the daemon's process, with all it can do: use only libraries you trust.

[filename](./bottom-copyright.md ':include')
