// test-dmcore.cpp
//
// Tests of the decision matrix on its own: matching, event texts, templates,
// the script engine and the program runner.
//
// This file is part of the VSCP (https://www.vscp.org)
//
// The MIT License (MIT)
//
// Copyright (C) 2000-2026 Ake Hedman and contributors, the VSCP project
// <info@vscp.org>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

#include <nlohmann/json.hpp>

#include "dmcore.h"
#include "jsengine.h"
#include "procrun.h"

using json = nlohmann::json;
using namespace dm;

static int g_passed = 0;
static int g_failed = 0;

static void
check(bool ok, const std::string &what)
{
  printf("%s: %s\n", ok ? "ok  " : "FAIL", what.c_str());
  ok ? g_passed++ : g_failed++;
}

static const uint8_t g_drv[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE,
                                   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01 };

// An event that owns its data
struct Ev {
  vscpEvent ev;
  std::vector<uint8_t> data;
  Ev(uint16_t c, uint16_t t, std::vector<uint8_t> d = {}, int prio = 3, uint8_t nick = 0x10)
    : data(std::move(d))
  {
    memset(&ev, 0, sizeof(ev));
    ev.head       = static_cast<uint16_t>(prio << 5);
    ev.vscp_class = c;
    ev.vscp_type  = t;
    for (int i = 0; i < 16; i++) {
      ev.GUID[i] = static_cast<uint8_t>(i);
    }
    ev.GUID[15] = nick;
    ev.sizeData = static_cast<uint16_t>(data.size());
    ev.pdata    = data.empty() ? nullptr : data.data();
  }
};

// A float measurement, CLASS1.MEASUREMENT
static std::vector<uint8_t>
measData(float value, int sensor = 0, int unit = 1)
{
  std::vector<uint8_t> d = { static_cast<uint8_t>(0xA0 | (unit << 3) | sensor) };
  uint32_t u;
  memcpy(&u, &value, 4);
  for (int i = 3; i >= 0; i--) {
    d.push_back(static_cast<uint8_t>(u >> (8 * i)));
  }
  return d;
}

// The names of the rows that fire for an event
static std::vector<std::string>
fired(Matrix &m, const vscpEvent &ev, double now = 0)
{
  std::vector<std::string> names;
  EventContext ctx;
  ctx.pev = &ev;
  ctx.now = now ? now : static_cast<double>(time(nullptr));
  m.match(ctx, [&](Row &r, EventContext &) { names.push_back(r.name); });
  return names;
}

static std::string
join(const std::vector<std::string> &v)
{
  std::string s;
  for (const std::string &x : v) {
    s += (s.empty() ? "" : ",") + x;
  }
  return s;
}

static Matrix
load(const json &rows, std::string &err, const std::vector<std::string> &scripts = {})
{
  Matrix m;
  err.clear();
  m.load(rows, scripts, err);
  return m;
}

static void
testTexts(void)
{
  uint8_t g[16];
  check(parseGuid("FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:01", g) && (0 == memcmp(g, g_drv, 16)),
        "a GUID is read");
  check(guidToString(g_drv) == "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:01", "a GUID is written");
  check(!parseGuid("FF:FF", g) && !parseGuid("-", g) && !parseGuid("FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:1G", g),
        "bad GUIDs are refused");

  double s = 0;
  check(parseSeconds(json("1h30m"), s) && (5400 == s), "\"1h30m\" is 5400 s");
  check(parseSeconds(json("250ms"), s) && (std::fabs(s - 0.25) < 1e-9), "\"250ms\" is 0.25 s");
  check(parseSeconds(json(12), s) && (12 == s) && !parseSeconds(json("5x"), s) && !parseSeconds(json("1h30"), s),
        "seconds as a number; bad times are refused");

  std::vector<std::string> args;
  std::string err;
  check(splitCommand("/bin/echo \"a b\" 'c d' e\\f \"x\\\"y\"", args, err) && (5 == args.size()) && ("a b" == args[1]) &&
          ("c d" == args[2]) && ("e\\f" == args[3]) && ("x\"y" == args[4]),
        "a command line is split, with quotes");
  check(!splitCommand("echo \"open", args, err) && !splitCommand("   ", args, err), "an open quote or nothing is refused");

  // Event strings
  vscpEvent ev;
  check(parseEvent("0,20,3,,,,-,1,2,0x03", g_drv, ev, err) && (20 == ev.vscp_class) && (3 == ev.vscp_type) &&
          (3 == ev.sizeData) && (3 == ev.pdata[2]) && (0 == memcmp(ev.GUID, g_drv, 16)) && (ev.year >= 2026),
        "an event string, with the driver's GUID and the time now");
  delete[] ev.pdata;
  check(parseEvent("96,10,6,7,2026-12-16T10:20:30Z,1234,00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F,0xA8",
                   g_drv,
                   ev,
                   err) &&
          (96 == ev.head) && (7 == ev.obid) && (2026 == ev.year) && (16 == ev.day) && (30 == ev.second) &&
          (1234 == ev.timestamp) && (0x0F == ev.GUID[15]) && (1 == ev.sizeData),
        "an event string with every field");
  std::string back = eventToString(&ev);
  check(back == "96,10,6,7,2026-12-16T10:20:30Z,1234,00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F,0xA8",
        "an event is written as an event string (" + back + ")");
  delete[] ev.pdata;
  check(parseEvent("{\"class\":1040,\"type\":6,\"priority\":1,\"data\":\"1,2,0x10\"}", g_drv, ev, err) &&
          (1040 == ev.vscp_class) && (0x20 == ev.head) && (3 == ev.sizeData) && (0x10 == ev.pdata[2]),
        "an event as JSON");
  delete[] ev.pdata;
  check(!parseEvent("0,20,3,,,,-,1,2,3,4,5,6,7,8,9", g_drv, ev, err), "a Level I event with 9 data bytes is refused");
  check(!parseEvent("0,70000,3", g_drv, ev, err) && !parseEvent("{\"type\":3}", g_drv, ev, err) &&
          !parseEvent("0,20,3,,,,-,256", g_drv, ev, err) && !parseEvent("0,20", g_drv, ev, err),
        "bad events are refused (" + err + ")");

  // Templates
  Ev e(10, 6, measData(21.5f, 2, 1), 2, 0x33);
  EventContext ctx;
  ctx.pev = &e.ev;
  ctx.now = 1797416430; // 2026-12-16T10:20:30Z
  Template t;
  check(t.compile("c={{class}} t={{type}} p={{priority}} n={{nickname}} v={{value}} u={{unit}} s={{sensor-index}} "
                  "d1={{data[1]}} d9={{data[9]}} row={{row}} now={{now}}",
                  err),
        "a template is compiled");
  std::string out = expand(t, ctx, "r1", g_drv);
  check(out == "c=10 t=6 p=2 n=51 v=21.5 u=1 s=2 d1=65 d9= row=r1 now=2026-12-16T10:20:30Z", "a template is filled in: " + out);
  check(t.compile("{{data}}|{{data-hex}}", err) && (expand(t, ctx, "", g_drv) == "170,65,172,0,0|0xAA,0x41,0xAC,0x00,0x00"),
        "{{data}} and {{data-hex}}");
  check(t.compile("{{json}}", err) && (json::parse(expand(t, ctx, "", g_drv))["measurement"]["value"] == 21.5),
        "{{json}} has the measurement");
  check(!t.compile("{{nothing}}", err) && !t.compile("{{class", err) && !t.compile("{{data[600]}}", err),
        "unknown fields are refused (" + err + ")");
}

static void
testMatching(void)
{
  std::string err;
  Matrix m = load(json::parse(R"([
    { "name" : "any" , "action" : "log" },
    { "name" : "c10", "class" : 10, "action" : "log" },
    { "name" : "c60-64", "class" : ["60-64", 1060], "type" : "6", "action" : "log" },
    { "name" : "prio", "class" : 20, "priority" : "0-1", "action" : "log" },
    { "name" : "guid", "class" : 20, "guid" : "00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:00",
      "guid-mask" : "FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:00", "action" : "log" },
    { "name" : "nick5", "class" : 20, "guid" : "00:00:00:00:00:00:00:00:00:00:00:00:00:00:00:05",
      "guid-mask" : "00:00:00:00:00:00:00:00:00:00:00:00:00:00:00:FF", "action" : "log" },
    { "name" : "data", "class" : 30, "data" : [ 1, null, { "mask" : "0xF0", "value" : "0x20" },
      { "index" : 5, "op" : ">=", "value" : 100 } ], "action" : "log" },
    { "name" : "bits", "class" : 31, "data" : [ { "index" : 0, "op" : "&", "value" : "0x81" } ], "action" : "log" },
    { "name" : "size", "class" : 32, "size-min" : 2, "size-max" : 3, "action" : "log" },
    { "name" : "obid", "class" : 33, "obid" : 9, "action" : "log" },
    { "name" : "head", "class" : 34, "head-mask" : "0x8000", "head" : "0x8000", "action" : "log" },
    { "name" : "off", "class" : 35, "enable" : false, "action" : "log" }
  ])"),
                  err);
  check(err.empty() && (12 == m.rows().size()), "12 rows are read " + err);

  check(join(fired(m, Ev(10, 6).ev)) == "any,c10", "class 10 fires 'any' and 'c10'");
  check(join(fired(m, Ev(62, 6).ev)) == "any,c60-64" && join(fired(m, Ev(1060, 6).ev)) == "any,c60-64" &&
          join(fired(m, Ev(62, 7).ev)) == "any",
        "class ranges and lists, with a type");
  check(join(fired(m, Ev(20, 1, {}, 1, 0x10).ev)) == "any,prio,guid" && join(fired(m, Ev(20, 1, {}, 2, 0x10).ev)) == "any,guid",
        "priority 0-1; the GUID with a mask on the nickname");
  check(join(fired(m, Ev(20, 1, {}, 3, 0x05).ev)) == "any,guid,nick5", "a nickname alone (the mask)");

  check(join(fired(m, Ev(30, 0, { 1, 99, 0x2F, 0, 0, 100 }).ev)) == "any,data", "data: equal, any, masked, >=");
  check(join(fired(m, Ev(30, 0, { 1, 99, 0x3F, 0, 0, 100 }).ev)) == "any" &&
          join(fired(m, Ev(30, 0, { 1, 99, 0x2F, 0, 0, 99 }).ev)) == "any" &&
          join(fired(m, Ev(30, 0, { 1, 99, 0x2F }).ev)) == "any",
        "data: a masked byte, a smaller byte or too few bytes do not match");
  check(join(fired(m, Ev(31, 0, { 0x80 }).ev)) == "any,bits" && join(fired(m, Ev(31, 0, { 0x7E }).ev)) == "any",
        "data: any of the bits");
  check(join(fired(m, Ev(32, 0, { 1, 2 }).ev)) == "any,size" && join(fired(m, Ev(32, 0, { 1 }).ev)) == "any" &&
          join(fired(m, Ev(32, 0, { 1, 2, 3, 4 }).ev)) == "any",
        "size-min and size-max");
  Ev eo(33, 0);
  eo.ev.obid = 9;
  check(join(fired(m, eo.ev)) == "any,obid" && join(fired(m, Ev(33, 0).ev)) == "any", "obid");
  Ev eh(34, 0);
  eh.ev.head |= 0x8000;
  check(join(fired(m, eh.ev)) == "any,head" && join(fired(m, Ev(34, 0).ev)) == "any", "head bits");
  check(join(fired(m, Ev(35, 0).ev)) == "any", "a disabled row does not fire");
  m.find("off")->bEnable = true;
  check(join(fired(m, Ev(35, 0).ev)) == "any,off", "it fires when it is enabled");

  // Measurements
  m = load(json::parse(R"([
    { "name" : "t2", "class" : [10, 1060], "type" : 6,
      "measurement" : { "sensor-index" : 2, "unit" : 1 }, "action" : "log" },
    { "name" : "hot", "class" : 10, "type" : 6, "measurement" : { "value" : { "op" : ">", "value" : 25 } }, "action" : "log" },
    { "name" : "hot-edge", "class" : 10, "type" : 6,
      "measurement" : { "value" : { "op" : ">", "value" : 25, "hysteresis" : 1 } }, "action" : "log" },
    { "name" : "cold-edge", "class" : 10, "type" : 6,
      "measurement" : { "value" : { "op" : "<", "value" : 5, "hysteresis" : 0.5 } }, "action" : "log" }
  ])"),
           err);
  check(err.empty(), "measurement rows are read " + err);
  check(join(fired(m, Ev(10, 6, measData(20, 2, 1)).ev)) == "t2" && join(fired(m, Ev(10, 6, measData(20, 1, 1)).ev)).empty(),
        "sensor index and unit");
  std::vector<uint8_t> lvl2(16, 0);
  lvl2[0] = 2; // sensor index
  lvl2[3] = 1; // unit
  double d = 22.5;
  uint64_t u;
  memcpy(&u, &d, 8);
  for (int i = 7; i >= 0; i--) {
    lvl2[4 + 7 - i] = static_cast<uint8_t>(u >> (8 * i));
  }
  lvl2.resize(12);
  check(join(fired(m, Ev(1060, 6, lvl2).ev)) == "t2", "a CLASS2.MEASUREMENT_FLOAT matches too");
  check(join(fired(m, Ev(10, 6, measData(26)).ev)) == "hot,hot-edge", "26 > 25: both fire");
  check(join(fired(m, Ev(10, 6, measData(27)).ev)) == "hot", "27: the edge row waits");
  check(join(fired(m, Ev(10, 6, measData(24.5)).ev)).empty() && join(fired(m, Ev(10, 6, measData(26)).ev)) == "hot",
        "24.5 is inside the hysteresis: not armed again");
  check(join(fired(m, Ev(10, 6, measData(23.9f)).ev)).empty() && join(fired(m, Ev(10, 6, measData(26)).ev)) == "hot,hot-edge",
        "below 24: armed again, and fires at 26");
  check(join(fired(m, Ev(10, 6, measData(4)).ev)) == "cold-edge" && join(fired(m, Ev(10, 6, measData(4)).ev)).empty() &&
          join(fired(m, Ev(10, 6, measData(5.6f)).ev)).empty() && join(fired(m, Ev(10, 6, measData(4.9f)).ev)) == "cold-edge",
        "a falling edge with hysteresis");

  // Time of day, weekdays, dates
  time_t now = time(nullptr);
  struct tm lt;
#ifdef _WIN32
  localtime_s(&lt, &now);
#else
  localtime_r(&now, &lt);
#endif
  int minute = lt.tm_hour * 60 + lt.tm_min;
  auto clock = [](int mins) {
    char b[8];
    mins = ((mins % 1440) + 1440) % 1440;
    snprintf(b, sizeof(b), "%02d:%02d", mins / 60, mins % 60);
    return std::string(b);
  };
  static const char *days[] = { "mon", "tue", "wed", "thu", "fri", "sat", "sun" };
  std::string today         = days[(lt.tm_wday + 6) % 7];
  std::string tomorrow      = days[(lt.tm_wday + 7) % 7];
  json jt                   = json::array();
  jt.push_back({ { "name", "now" }, { "time", { { "from", clock(minute - 5) }, { "to", clock(minute + 5) } } }, { "action", "log" } });
  jt.push_back({ { "name", "later" }, { "time", { { "from", clock(minute + 60) }, { "to", clock(minute + 120) } } }, { "action", "log" } });
  jt.push_back({ { "name", "today" }, { "time", { { "weekdays", today } } }, { "action", "log" } });
  jt.push_back({ { "name", "tomorrow" }, { "time", { { "weekdays", json::array({ tomorrow }) } } }, { "action", "log" } });
  jt.push_back({ { "name", "past" }, { "time", { { "date-to", "2020-01-01" } } }, { "action", "log" } });
  m = load(jt, err);
  bool edge = (minute < 6) || (minute > 1433) || (minute + 120 >= 1440);
  check(err.empty() && (edge || (join(fired(m, Ev(1, 1).ev)) == "now,today")),
        "time windows, weekdays and dates (" + join(fired(m, Ev(1, 1).ev)) + ")");

  // min-interval and stop
  m = load(json::parse(R"([
    { "name" : "slow", "class" : 40, "min-interval" : "10s", "action" : "log" },
    { "name" : "first", "class" : 41, "stop" : true, "action" : "log" },
    { "name" : "second", "class" : 41, "action" : "log" }
  ])"),
           err);
  check(join(fired(m, Ev(40, 0).ev, 1000)) == "slow" && join(fired(m, Ev(40, 0).ev, 1005)).empty() &&
          join(fired(m, Ev(40, 0).ev, 1010.5)) == "slow" && (3 == m.find("slow")->matches) && (2 == m.find("slow")->fired),
        "min-interval: a match in between is counted, not fired");
  check(join(fired(m, Ev(41, 0).ev)) == "first", "stop: no more rows after it");

  // Actions
  m = load(json::parse(R"J([
    { "name" : "s", "action" : "send-event", "argument" : "0,20,3,,,,-,{{data[0]}}" },
    { "name" : "p", "action" : "program", "argument" : "/bin/echo \"{{class}} x\" {{type}}" },
    { "name" : "l", "action" : "library", "argument" : "lib.so;fn;arg {{class}}" },
    { "name" : "j1", "action" : "script", "argument" : "stored;hello" },
    { "name" : "j2", "action" : "script", "argument" : "vscp.log(event.class)" }
  ])J"),
           err,
           { "stored" });
  check(err.empty() && (3 == m.rows()[1].argv.size()) && ("lib.so" == m.rows()[2].target) && ("fn" == m.rows()[2].function) &&
          (0 == m.rows()[3].scriptId) && ("hello" == m.rows()[3].tmpl.text()) && (-1 == m.rows()[4].scriptId),
        "actions are read " + err);

  // Bad rows
  const char *bad[] = {
    R"([{ "class" : "x", "action" : "log" }])",
    R"([{ "class" : 70000, "action" : "log" }])",
    R"([{ "priority" : 8, "action" : "log" }])",
    R"([{ "guid" : "01:02", "action" : "log" }])",
    R"([{ "data" : [ 300 ], "action" : "log" }])",
    R"([{ "data" : [ { "op" : "~", "value" : 1 } ], "action" : "log" }])",
    R"([{ "measurement" : { "value" : { "op" : ">" } }, "action" : "log" }])",
    R"([{ "time" : { "from" : "25:00" }, "action" : "log" }])",
    R"([{ "time" : { "weekdays" : "someday" }, "action" : "log" }])",
    R"([{ "min-interval" : "soon", "action" : "log" }])",
    R"([{ "action" : "dance" }])",
    R"([{ "action" : "send-event", "argument" : "0,20" }])",
    R"([{ "action" : "send-event", "argument" : "0,20,3,,,,-,{{bad}}" }])",
    R"([{ "action" : "library", "argument" : "lib.so" }])",
    R"([{ "action" : "program", "argument" : "" }])",
    R"([{ "action" : "script", "argument" : "" }])",
    R"([{ "name" : "a", "action" : "log" }, { "name" : "a", "action" : "log" }])",
  };
  int refused = 0;
  for (const char *b : bad) {
    load(json::parse(b), err);
    if (!err.empty()) {
      refused++;
    }
    else {
      printf("      not refused: %s\n", b);
    }
  }
  check(refused == static_cast<int>(sizeof(bad) / sizeof(bad[0])),
        "bad rows are refused (" + std::to_string(refused) + " of " + std::to_string(sizeof(bad) / sizeof(bad[0])) + ")");
}

static void
testSpeed(void)
{
  // 1000 rows, each for its own class/type, and a few that match all
  json rows = json::array();
  for (int i = 0; i < 1000; i++) {
    rows.push_back({ { "name", "r" + std::to_string(i) },
                     { "class", 10 + (i % 50) },
                     { "type", i / 50 },
                     { "data", json::array({ i & 0xFF }) },
                     { "action", "log" } });
  }
  std::string err;
  Matrix m = load(rows, err);
  std::vector<Ev> events;
  for (int i = 0; i < 1000; i++) {
    events.emplace_back(10 + (i % 50), i / 50, std::vector<uint8_t>{ static_cast<uint8_t>(i & 0xFF), 0, 0 });
  }
  size_t hits = 0;
  const int N = 2000000;
  auto t0     = std::chrono::steady_clock::now();
  for (int i = 0; i < N; i++) {
    EventContext ctx;
    ctx.pev = &events[i % 1000].ev;
    ctx.now = 1000;
    hits += m.match(ctx, [](Row &, EventContext &) {});
  }
  double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  check(hits == static_cast<size_t>(N), "1000 rows: each event fires its own row");
  printf("      speed: %.0f ns to match an event against 1000 rows (%.1f million events/s)\n", s / N * 1e9, N / s / 1e6);

  // Rows that all must be checked: 100 rows for one class, with data and GUID conditions
  rows = json::array();
  for (int i = 0; i < 100; i++) {
    rows.push_back({ { "name", "q" + std::to_string(i) },
                     { "class", 20 },
                     { "guid", "00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:00" },
                     { "guid-mask", "FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:00" },
                     { "data", json::array({ i }) },
                     { "action", "log" } });
  }
  m       = load(rows, err);
  Ev e20  = Ev(20, 3, { 42, 1, 2 });
  hits    = 0;
  t0      = std::chrono::steady_clock::now();
  for (int i = 0; i < N / 4; i++) {
    EventContext ctx;
    ctx.pev = &e20.ev;
    ctx.now = 1000;
    hits += m.match(ctx, [](Row &, EventContext &) {});
  }
  s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  check(hits == static_cast<size_t>(N / 4), "100 rows for one class: one fires");
  printf("      speed: %.0f ns to check an event against 100 rows of its class (%.1f ns a row)\n",
         s / (N / 4) * 1e9,
         s / (N / 4) * 1e9 / 100);

  // A measurement with a value condition: the decoding is part of it
  rows = json::parse(R"([{ "name" : "hot", "class" : 10, "type" : 6,
    "measurement" : { "sensor-index" : 0, "value" : { "op" : ">", "value" : 25 } }, "action" : "log" }])");
  m    = load(rows, err);
  Ev em(10, 6, measData(26));
  hits = 0;
  t0   = std::chrono::steady_clock::now();
  for (int i = 0; i < N; i++) {
    EventContext ctx;
    ctx.pev = &em.ev;
    ctx.now = 1000;
    hits += m.match(ctx, [](Row &, EventContext &) {});
  }
  s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  check(hits == static_cast<size_t>(N), "a measurement row");
  printf("      speed: %.0f ns to decode a measurement and check its value\n", s / N * 1e9);
}

// What a send-event action costs: fill in the argument and read the event
static void
testSendSpeed(void)
{
  std::string err;
  Ev e(10, 6, measData(21.5f));
  const char *args[] = { "0,20,3,,,,-,1,2,3", "0,20,3,,,,-,{{data[0]}},{{sensor-index}},{{nickname}}",
                         "{ \"class\" : 20, \"type\" : 3, \"data\" : [ {{data[0]}}, 2, 3 ] }", "{{event}}" };
  for (const char *a : args) {
    Template t;
    t.compile(a, err);
    const int N = 200000;
    auto t0     = std::chrono::steady_clock::now();
    size_t n    = 0;
    for (int i = 0; i < N; i++) {
      EventContext ctx;
      ctx.pev = &e.ev;
      ctx.now = 1000;
      vscpEvent ev;
      if (parseEvent(expand(t, ctx, "r", g_drv), g_drv, ev, err)) {
        n++;
        delete[] ev.pdata;
      }
    }
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    check(n == static_cast<size_t>(N), std::string("send-event ") + a);
    printf("      speed: %.2f us to make the event of '%s'\n", s / N * 1e6, a);
  }
}

static void
testScripts(void)
{
  std::mutex mx;
  std::vector<std::string> logs, sent;
  std::vector<std::pair<std::string, bool>> enabled;
  ScriptHost host;
  host.log = [&](int, const std::string &t) {
    std::lock_guard<std::mutex> l(mx);
    logs.push_back(t);
  };
  host.send = [&](const std::string &t, std::string &) {
    std::lock_guard<std::mutex> l(mx);
    sent.push_back(t);
    return true;
  };
  host.enableRow = [&](const std::string &r, bool b) {
    std::lock_guard<std::mutex> l(mx);
    enabled.emplace_back(r, b);
    return true;
  };
  host.driverGuid = guidToString(g_drv);

  std::vector<ScriptUnit> units = {
    { "count", "vscp.state.n = (vscp.state.n || 0) + 1; vscp.log('n', vscp.state.n, vscp.row, vscp.argument);" },
    { "send", "vscp.send({ class : 20, type : 3, data : [ event.data[0], event.measurement ? 1 : 0 ] }); "
              "vscp.send('0,30,5,,,,-,9'); vscp.enableRow('other', false);" },
    { "loop", "while (true) {}" },
    { "throw", "null.x = 1;" },
    { "global", "if (typeof total === 'undefined') { total = 0; } total += event.class; vscp.debug(total);" },
  };
  ScriptEngine js;
  std::string err;
  check(js.start(units, host, 50, 100, err), "the script engine starts " + err);

  Ev em(10, 6, measData(21.5f));
  std::string evJson = eventToJson(&em.ev).dump();
  for (int i = 0; i < 3; i++) {
    js.post({ 0, "r1", "arg" + std::to_string(i), evJson });
  }
  js.post({ 1, "r2", "", evJson });
  js.drain();
  {
    std::lock_guard<std::mutex> l(mx);
    check((3 == logs.size()) && ("n 3 r1 arg2" == logs[2]), "vscp.state is kept between runs; vscp.row and vscp.argument");
    check((2 == sent.size()) && (json::parse(sent[0])["data"] == json::array({ 0xA8, 1 })) && ("0,30,5,,,,-,9" == sent[1]),
          "vscp.send with an object and an event string; event.data and event.measurement");
    check((1 == enabled.size()) && ("other" == enabled[0].first) && !enabled[0].second, "vscp.enableRow");
    logs.clear();
  }
  auto t0 = std::chrono::steady_clock::now();
  js.post({ 2, "r3", "", evJson });
  js.post({ 0, "r1", "", evJson });
  js.drain();
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  {
    std::lock_guard<std::mutex> l(mx);
    check((ms < 1000) && (2 == logs.size()) && (std::string::npos != logs[0].find("ran too long")) && ("n 4 r1 " == logs[1]),
          "an endless loop is stopped after the timeout, and the next script runs (" + std::to_string(static_cast<int>(ms)) + " ms)");
    logs.clear();
  }
  js.post({ 3, "r4", "", evJson });
  js.post({ 4, "r5", "", evJson });
  js.post({ 4, "r5", "", evJson });
  js.drain();
  {
    std::lock_guard<std::mutex> l(mx);
    check((3 == logs.size()) && (std::string::npos != logs[0].find("TypeError")) && ("20" == logs[2]),
          "an exception is logged; globals are kept between runs");
  }
  check((js.failures() == 2) && (js.runs() == 9), "runs and failures are counted");

  // Speed: a script that does a little
  std::vector<ScriptUnit> fast = { { "fast", "if (event.data[0] > 100) { vscp.state.n = (vscp.state.n || 0) + 1; }" } };
  ScriptEngine js2;
  js2.start(fast, host, 100, 1000000, err);
  const int N = 20000;
  t0          = std::chrono::steady_clock::now();
  for (int i = 0; i < N; i++) {
    js2.post({ 0, "r", "", evJson });
  }
  js2.drain();
  double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  check(js2.runs() == static_cast<uint64_t>(N), "20000 script runs");
  printf("      speed: %.1f us a script run, with the event as an object (%.0f runs/s)\n", s / N * 1e6, N / s);
  js2.stop();
  js.stop();

  ScriptEngine js3;
  std::vector<ScriptUnit> broken = { { "broken", "function (" } };
  check(!js3.start(broken, host, 100, 10, err) && (std::string::npos != err.find("broken")),
        "a script that does not compile is refused: " + err);

  // No modules: a script can not read files with import
  ScriptEngine js4;
  std::vector<ScriptUnit> imp = { { "import", "import('/etc/hostname').then(function (m) { vscp.log(m); });" } };
  check(!js4.start(imp, host, 100, 10, err), "import() is not there: a script can not load files");
}

static void
testPrograms(void)
{
#ifndef _WIN32
  namespace fs = std::filesystem;
  fs::path dir = fs::temp_directory_path() / ("dmcore-test-" + std::to_string(getpid()));
  fs::create_directories(dir);
  std::mutex mx;
  std::vector<std::string> logs;
  ProgramRunner pr;
  pr.start(2, 0.5, 10, [&](int, const std::string &t) {
    std::lock_guard<std::mutex> l(mx);
    logs.push_back(t);
  });
  std::string out = (dir / "out.txt").string();
  ProgramJob job;
  job.row  = "p";
  job.argv = { "sh", "-c", "echo \"$VSCP_ROW $1\" > " + out, "sh", "an argument" };
  job.env  = { { "VSCP_ROW", "row-name" } };
  auto t0  = std::chrono::steady_clock::now();
  pr.post(std::move(job));
  pr.drain();
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::ifstream in(out);
  std::string line;
  std::getline(in, line);
  check("row-name an argument" == line, "a program runs with its arguments and the event in the environment");
  printf("      speed: %.1f ms to start and finish a shell\n", ms);

  t0 = std::chrono::steady_clock::now();
  pr.post({ "slow", { "sleep", "5" }, {} });
  pr.post({ "missing", { "/no/such/program" }, {} });
  pr.post({ "fails", { "sh", "-c", "exit 3" }, {} });
  pr.drain();
  ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  {
    std::lock_guard<std::mutex> l(mx);
    std::string all;
    for (const std::string &s : logs) {
      all += s + "\n";
    }
    check((ms < 2000) && (std::string::npos != all.find("ran too long")) && (std::string::npos != all.find("missing")) &&
            (std::string::npos != all.find("ended with 3")),
          "a program that runs too long is stopped; a missing or failing program is logged");
  }
  check((3 == pr.failures()), "failures are counted (" + std::to_string(pr.failures()) + ")");
  pr.stop();
  fs::remove_all(dir);
#endif
}

int
main(void)
{
  testTexts();
  testMatching();
  testSpeed();
  testSendSpeed();
  testScripts();
  testPrograms();
  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
