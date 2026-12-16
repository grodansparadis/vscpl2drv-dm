# How fast it is

The decision matrix is made to answer quickly. This page says where the time goes from an event in to what a row does, with the figures measured by the test programs, and how to work out the response time of your own rows.

All figures are measured on a PC with an AMD FX-6350 (from 2012) running Linux, with `build/test-dmcore` and `build/test-dm`. They print these figures: run them on your own computer to get its figures. They are not measured on a Raspberry Pi (the CI runs the tests there under QEMU, which is far slower than a real Pi and says nothing about one).

## The path of an event

```
VSCPWrite ──► queue ──► matching thread ──► rows ──► actions ──► queue ──► VSCPRead
 (daemon)                (wakes up)          (index)   (at once or        (daemon)
                                                        queued)
```

1. **In.** The daemon hands the event to the driver with `VSCPWrite`. The driver copies it to a queue and returns: the daemon waits 0.4-1 µs.
2. **Wake-up.** The matching thread wakes up. That is the operating system's work and takes some 5-10 µs on a PC. When events come close together the thread is still awake and takes them at once, all that are waiting.
3. **Matching.** The rows that can match the event's class and type are looked up: the list is made the first time a class/type pair is seen and kept. Only those rows are checked, the cheap conditions first.
4. **Actions.** `send-event`, `log` and `library` run at once in the matching thread. `program` and `script` are put in queues and run by threads of their own, so the matching never waits for them.
5. **Out.** An event a row sends is put in the queue to the daemon, whose thread waits in `VSCPRead` and wakes up (5-10 µs again).

## Measured

| Step | Time |
|------|------|
| `VSCPWrite` (what the daemon waits) | 0.4-1 µs |
| Match an event against 1000 rows, each for its own class/type | 0.065 µs |
| Check one more row of the event's class/type (with GUID and data conditions) | 0.015 µs |
| Decode a measurement and check its value | 0.06 µs |
| send-event, a fixed event or `{{event}}` (copied), with the matching | 0.6-0.8 µs |
| send-event with fields, as an event string, with the matching | 2.2-3.1 µs |
| send-event with fields, as JSON (the event made from the text alone) | 2.9 µs |
| log, with the matching | 1.7-2.1 µs (the line is written by the log thread) |
| library, with the matching | the function's own time, plus 0.2-0.4 µs |
| script, one run (the event made into a JavaScript object, a few lines run) | 18-23 µs |
| program, start and end of a shell | 1.5 ms (and what the program does) |

Events checked by the driver, with rows that do not match them: **1-2.4 million a second**.

From the event in to the event a row sends ready for the daemon (2000 events each, `test-dm`):

| Action | Median | 99 % of the events within |
|--------|--------|---------------------------|
| send-event | 15-30 µs | 22-180 µs |
| library (the test function builds JSON, logs and sends an event) | 27-46 µs | 56-130 µs |
| script (a one-line script that sends an event) | 44-48 µs | 70-220 µs |

The figures are from several runs. Almost all of the time of a send-event is the two wake-ups (steps 2 and 5): the matching and the sending take under a microsecond. How long the slowest events take depends on what else the computer does: now and then one takes a millisecond or more, when the operating system runs something else first.

## Working out the response time

The time from an event in to the event a row sends is about

> **t = t<sub>wake</sub> + t<sub>match</sub> + t<sub>actions before</sub> + t<sub>action</sub> + t<sub>wake</sub>**

* **t<sub>wake</sub>**: 5-10 µs on a PC each (0 for the first wake-up if the driver is busy).
* **t<sub>match</sub>** ≈ 0.06 µs + 0.015 µs × the number of rows for the event's class and type (+ 0.06 µs if a row checks a measurement). Rows for other classes and types cost nothing.
* **t<sub>actions before</sub>**: the actions of the rows before this one that fire for the same event and run at once (send-event, log, library). Programs and scripts only cost the time to queue them (under 1 µs).
* **t<sub>action</sub>**: from the table above. For a script add one more wake-up (the script thread) and the time of the scripts queued before it.

**Example.** 300 rows, 12 of them for CLASS1.MEASUREMENT temperatures. A temperature makes two rows fire: first a send-event with fields, then a script.

* Matching: 0.06 + 12 × 0.015 + 0.06 = 0.3 µs.
* The send-event's event: 7 + 0.3 + 2.5 + 7 ≈ **17 µs**.
* The script's event: 7 + 0.3 + 2.5 + 0.5 (queue) + 7 (script thread) + 20 (the run) + 1.3 (its event) + 7 ≈ **46 µs**.

**How many events.** The matching thread spends t<sub>match</sub> + t<sub>actions</sub> on each event: some 3 µs in the example, so it keeps up with some 300 000 events a second. Scripts run one at a time: at 20 µs a run, some 50 000 runs a second. Programs: as many at once as `program-threads`.

## Time on the way to and from the driver

The figures are for the driver. The VSCP daemon adds its own time: an event from a node goes through the daemon's interface and queues before `VSCPWrite`, and the event a row sends goes through the daemon's queues and on to the clients and interfaces. On a CAN bus at 125 kbit/s an event alone takes about 1 ms on the wire: the decision matrix is a small part of the time.

## Making it faster

* Give each row a `class` and `type`: only the rows for an event's class and type are checked.
* Put rows that fire often first, and use `stop` when the rest need not be checked.
* Use a fixed event, or `{{event}}`, in send-event when you can: it is only copied.
* Use a library for work that must be fast and is more than sending an event. Use scripts and programs for what can wait some tens of microseconds, or milliseconds.
* Keep library functions short: while one runs, no event is matched.

[filename](./bottom-copyright.md ':include')
