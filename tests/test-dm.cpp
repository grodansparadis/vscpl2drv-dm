// test-dm.cpp
//
// Loads the driver through the Level II driver API and runs every action:
// send-event, log, program, library (with test-action) and script, the HLO
// commands, a reload, refused configurations, and how fast it all is.
//
//   test-dm path/to/libvscpl2drv-dm.so path/to/test-action.so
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

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#define getpid _getpid
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

#include <canal.h>
#include <nlohmann/json.hpp>
#include <vscp-class.h>
#include <vscp-type.h>
#include <vscp.h>

using json   = nlohmann::json;
namespace fs = std::filesystem;

typedef long (*fnOpen)(const char *, const char *);
typedef int (*fnClose)(long);
typedef int (*fnWrite)(long, const vscpEvent *, unsigned long);
typedef int (*fnRead)(long, vscpEvent *, unsigned long);

static fnOpen pOpen;
static fnClose pClose;
static fnWrite pWrite;
static fnRead pRead;

static int g_passed = 0;
static int g_failed = 0;

static const uint8_t g_guid[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE,
                                    0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x03 };
static const uint8_t g_node[16] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                                    0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10 };

static void
check(bool ok, const std::string &what)
{
  printf("%s: %s\n", ok ? "ok  " : "FAIL", what.c_str());
  ok ? g_passed++ : g_failed++;
}

static void
sleepMs(int ms)
{
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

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

static void
sendTo(long h, uint16_t vscpClass, uint16_t vscpType, std::vector<uint8_t> data, const uint8_t *guid = g_node)
{
  vscpEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.head       = 0x60;
  ev.vscp_class = vscpClass;
  ev.vscp_type  = vscpType;
  ev.obid       = 77;
  memcpy(ev.GUID, guid, 16);
  ev.sizeData = static_cast<uint16_t>(data.size());
  ev.pdata    = data.empty() ? nullptr : data.data();
  pWrite(h, &ev, 0);
}

struct rxEvent {
  uint16_t vscpClass = 0;
  uint16_t vscpType  = 0;
  uint16_t head      = 0;
  uint32_t obid      = 0;
  uint8_t guid[16]   = { 0 };
  std::vector<uint8_t> data;
};

// Read events until none comes for quietMs
static std::vector<rxEvent>
collect(long h, int quietMs = 300)
{
  std::vector<rxEvent> out;
  for (;;) {
    vscpEvent ev;
    memset(&ev, 0, sizeof(ev));
    if (CANAL_ERROR_SUCCESS != pRead(h, &ev, quietMs)) {
      break;
    }
    rxEvent r;
    r.vscpClass = ev.vscp_class;
    r.vscpType  = ev.vscp_type;
    r.head      = ev.head;
    r.obid      = ev.obid;
    memcpy(r.guid, ev.GUID, 16);
    if (ev.pdata) {
      r.data.assign(ev.pdata, ev.pdata + ev.sizeData);
    }
    delete[] ev.pdata;
    out.push_back(r);
  }
  return out;
}

// Wait for one event of a class/type
static bool
waitFor(long h, uint16_t c, uint16_t t, rxEvent &got, int timeoutMs = 3000)
{
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  while (std::chrono::steady_clock::now() < end) {
    vscpEvent ev;
    memset(&ev, 0, sizeof(ev));
    if (CANAL_ERROR_SUCCESS != pRead(h, &ev, 50)) {
      continue;
    }
    bool bMatch = (ev.vscp_class == c) && (ev.vscp_type == t);
    if (bMatch) {
      got.vscpClass = ev.vscp_class;
      got.vscpType  = ev.vscp_type;
      got.head      = ev.head;
      got.obid      = ev.obid;
      memcpy(got.guid, ev.GUID, 16);
      got.data.clear();
      if (ev.pdata) {
        got.data.assign(ev.pdata, ev.pdata + ev.sizeData);
      }
    }
    delete[] ev.pdata;
    if (bMatch) {
      return true;
    }
  }
  return false;
}

// An HLO command and its answer
static json
hlo(long h, const json &cmd, int timeoutMs = 3000)
{
  std::string text = cmd.dump();
  std::vector<uint8_t> d(g_guid, g_guid + 16);
  d.push_back(0x20);
  d.insert(d.end(), text.begin(), text.end());
  sendTo(h, VSCP_CLASS2_HLO, VSCP2_TYPE_HLO_COMMAND, d);
  rxEvent r;
  if (!waitFor(h, VSCP_CLASS2_HLO, VSCP2_TYPE_HLO_RESPONSE, r, timeoutMs) || (r.data.size() < 17)) {
    return json::object();
  }
  try {
    return json::parse(std::string(r.data.begin() + 17, r.data.end()));
  }
  catch (...) {
    return json::object();
  }
}

static double
percentile(std::vector<double> v, double p)
{
  if (v.empty()) {
    return 0;
  }
  std::sort(v.begin(), v.end());
  size_t i = static_cast<size_t>(p * (v.size() - 1) + 0.5);
  return v[std::min(i, v.size() - 1)];
}

// The time from VSCPWrite until VSCPRead gives the answer
static std::vector<double>
latency(long h, uint16_t c, uint16_t t, std::vector<uint8_t> data, uint16_t rc, uint16_t rt, int n)
{
  std::vector<double> us;
  for (int i = 0; i < n; i++) {
    auto t0 = std::chrono::steady_clock::now();
    sendTo(h, c, t, data);
    rxEvent r;
    if (!waitFor(h, rc, rt, r, 2000)) {
      break;
    }
    us.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
  }
  return us;
}

static std::string
fmtLatency(const std::vector<double> &us)
{
  char buf[120];
  snprintf(buf, sizeof(buf), "median %.0f us, 99%% below %.0f us", percentile(us, 0.5), percentile(us, 0.99));
  return buf;
}

int
main(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: test-dm path/to/libvscpl2drv-dm.so path/to/test-action.so\n");
    return 2;
  }
  std::string actionLib = fs::absolute(argv[2]).string();
#ifdef _WIN32
  HMODULE lib = LoadLibraryA(argv[1]);
  if (!lib) {
    printf("Can not load %s\n", argv[1]);
    return 2;
  }
  pOpen  = reinterpret_cast<fnOpen>(GetProcAddress(lib, "VSCPOpen"));
  pClose = reinterpret_cast<fnClose>(GetProcAddress(lib, "VSCPClose"));
  pWrite = reinterpret_cast<fnWrite>(GetProcAddress(lib, "VSCPWrite"));
  pRead  = reinterpret_cast<fnRead>(GetProcAddress(lib, "VSCPRead"));
#else
  void *lib = dlopen(argv[1], RTLD_NOW);
  if (!lib) {
    printf("Can not load %s: %s\n", argv[1], dlerror());
    return 2;
  }
  pOpen  = reinterpret_cast<fnOpen>(dlsym(lib, "VSCPOpen"));
  pClose = reinterpret_cast<fnClose>(dlsym(lib, "VSCPClose"));
  pWrite = reinterpret_cast<fnWrite>(dlsym(lib, "VSCPWrite"));
  pRead  = reinterpret_cast<fnRead>(dlsym(lib, "VSCPRead"));
#endif
  check(pOpen && pClose && pWrite && pRead, "the driver API is found");

  fs::path dir = fs::temp_directory_path() / ("vscpl2drv-dm-test-" + std::to_string(getpid()));
  fs::create_directories(dir);
  std::string progOut = (dir / "program.txt").string();
  std::string cfgPath = (dir / "dm.json").string();

  json programRow = { { "name", "program" }, { "class", 42 }, { "action", "program" } };
#ifdef _WIN32
  programRow["argument"] = "cmd /c \"echo %VSCP_ROW% {{type}} %VSCP_CLASS%> " + progOut + "\"";
#else
  programRow["argument"] = "sh -c 'echo \"$VSCP_ROW {{type}} $VSCP_CLASS $1\" > " + progOut + "' sh \"{{data}}\"";
#endif

  json cfg = {
    { "logging", { { "console-enable-log", true }, { "console-log-level", "error" } } },
    { "script-timeout", "300ms" },
    { "program-timeout", "10s" },
    { "scripts",
      json::array({ { { "name", "counter" },
                      { "code",
                        json::array({ "vscp.state.n = (vscp.state.n || 0) + 1;",
                                      "vscp.send({ class : 20, type : 4, data : [ vscp.state.n, Number(vscp.argument) ] });" }) } },
                    { { "name", "fast" }, { "code", "vscp.send('0,100,4,,,,-,' + event.data[0]);" } } }) },
    { "rows",
      json::array({
        { { "name", "forward" }, { "class", 30 }, { "type", 1 }, { "action", "send-event" }, { "argument", "{{event}}" } },
        { { "name", "hot" },
          { "class", 10 },
          { "type", 6 },
          { "measurement", { { "sensor-index", 0 }, { "value", { { "op", ">" }, { "value", 25 }, { "hysteresis", 1 } } } } },
          { "action", "send-event" },
          { "argument", "{\"class\":20,\"type\":3,\"priority\":1,\"data\":[{{sensor-index}},{{unit}},{{nickname}}]}" } },
        { { "name", "lib" }, { "class", 40 }, { "action", "library" }, { "argument", actionLib + ";dm_echo;hello {{class}}" } },
        { { "name", "lib-fail" }, { "class", 41 }, { "action", "library" }, { "argument", actionLib + ";dm_fail" } },
        programRow,
        { { "name", "log" }, { "class", 43 }, { "action", "log" }, { "argument", "got {{class}}:{{type}} from {{guid}}" } },
        { { "name", "own" }, { "class", 44 }, { "action", "send-event" }, { "argument", "0,44,2,,,,-," } },
        { { "name", "off" }, { "class", 45 }, { "enable", false }, { "action", "send-event" }, { "argument", "0,45,2,,,,-," } },
        { { "name", "script" }, { "class", 50 }, { "action", "script" }, { "argument", "counter;{{data[0]}}" } },
        { { "name", "inline" },
          { "class", 51 },
          { "action", "script" },
          { "argument", "vscp.send('0,20,5,,,,-,' + event.data.length); vscp.enableRow('forward', false);" } },
        { { "name", "fast-send" }, { "class", 100 }, { "type", 1 }, { "action", "send-event" }, { "argument", "0,100,2,,,,-,1" } },
        { { "name", "fast-fields" }, { "class", 100 }, { "type", 7 }, { "action", "send-event" }, { "argument", "0,100,8,,,,-,{{data[0]}},{{nickname}}" } },
        { { "name", "fast-nothing" }, { "class", 100 }, { "type", 9 }, { "action", "library" }, { "argument", actionLib + ";dm_nothing" } },
        { { "name", "fast-log" }, { "class", 100 }, { "type", 11 }, { "action", "log" }, { "argument", "{{class}} {{type}}" } },
        { { "name", "fast-lib" }, { "class", 100 }, { "type", 3 }, { "action", "library" }, { "argument", actionLib + ";dm_echo" } },
        { { "name", "fast-script" }, { "class", 100 }, { "type", 5 }, { "action", "script" }, { "argument", "fast" } },
        { { "name", "disabler" }, { "class", 52 }, { "action", "library" }, { "argument", actionLib + ";dm_disable;lib" } },
      }) },
  };
  {
    std::ofstream out(cfgPath);
    out << cfg.dump(2);
  }

  long h = pOpen(cfgPath.c_str(), reinterpret_cast<const char *>(g_guid));
  check(h > 0, "the driver opens with 17 rows");
  if (h <= 0) {
    return 1;
  }

  // send-event
  sendTo(h, 30, 1, { 1, 2, 3 });
  rxEvent r;
  check(waitFor(h, 30, 1, r) && (0 == memcmp(r.guid, g_node, 16)) && (r.data == std::vector<uint8_t>{ 1, 2, 3 }) &&
          (77 == r.obid) && (0x60 == (r.head & 0xE0)),
        "send-event {{event}} sends the event on as it is");
  sendTo(h, 10, 6, measData(26, 0, 1));
  check(waitFor(h, 20, 3, r) && (r.data == std::vector<uint8_t>{ 0, 1, 0x10 }) && (0 == memcmp(r.guid, g_guid, 16)) &&
          (0x20 == (r.head & 0xE0)),
        "a measurement above 25: an event (JSON with fields) from the driver's GUID, priority 1");
  sendTo(h, 10, 6, measData(27, 0, 1));
  sendTo(h, 10, 6, measData(26, 1, 1));
  auto evs = collect(h);
  check(evs.empty(), "no more events until it is below 24 (and sensor 1 does not match)");
  sendTo(h, 10, 6, measData(23, 0, 1));
  sendTo(h, 10, 6, measData(25.5, 0, 1));
  check(waitFor(h, 20, 3, r), "below 24 and above 25 again: it fires again");

  // library
  sendTo(h, 40, 9, {});
  check(waitFor(h, 20, 3, r) && (r.data == std::vector<uint8_t>{ 40, 0, 0, 8 }), "a library function is called and sends an event");
  sendTo(h, 41, 0, {});
  sleepMs(100);
  json row = hlo(h, { { "op", "row" }, { "name", "lib-fail" } });
  check((1 == row.value("fired", 0)) && (1 == row.value("errors", 0)), "a library function that fails is counted as an error");

  // program
  fs::remove(progOut);
  sendTo(h, 42, 7, { 5, 6 });
  std::string line;
  for (int i = 0; (i < 100) && line.empty(); i++) {
    sleepMs(50);
    std::ifstream in(progOut);
    std::getline(in, line);
  }
  while (!line.empty() && ((' ' == line.back()) || ('\r' == line.back()))) {
    line.pop_back();
  }
#ifdef _WIN32
  check(0 == line.find("program 7 42"), "a program runs with the event in its arguments and environment: " + line);
#else
  check("program 7 42 5,6" == line, "a program runs with the event in its arguments and environment: " + line);
#endif

  // log, own events, a disabled row
  sendTo(h, 43, 1, {});
  sendTo(h, 44, 1, {}, g_guid);
  sendTo(h, 45, 1, {});
  evs = collect(h);
  row = hlo(h, { { "op", "row" }, { "name", "log" } });
  check((1 == row.value("fired", 0)) && evs.empty(), "log; the driver's own events and disabled rows do nothing");
  sendTo(h, 44, 1, {});
  check(waitFor(h, 44, 2, r), "the same event from another node fires");

  // scripts
  sendTo(h, 50, 0, { 11 });
  sendTo(h, 50, 0, { 12 });
  bool b1 = waitFor(h, 20, 4, r) && (r.data == std::vector<uint8_t>{ 1, 11 });
  bool b2 = waitFor(h, 20, 4, r) && (r.data == std::vector<uint8_t>{ 2, 12 });
  check(b1 && b2, "a stored script runs with the argument, keeps its state and sends events");
  sendTo(h, 51, 0, { 1, 2, 3, 4 });
  check(waitFor(h, 20, 5, r) && (r.data == std::vector<uint8_t>{ 4 }), "a row's own JavaScript runs");
  sleepMs(100);
  sendTo(h, 30, 1, { 1 });
  evs = collect(h);
  check(evs.empty() && !hlo(h, { { "op", "row" }, { "name", "forward" } }).value("enable", true),
        "vscp.enableRow disabled the row 'forward'");

  // HLO
  json j = hlo(h, { { "op", "help" } });
  check(j.contains("ops") && ("ok" == j.value("result", "")), "HLO help");
  j = hlo(h, { { "op", "enable" }, { "name", "forward" } });
  sendTo(h, 30, 1, { 9 });
  check(j.value("enable", false) && waitFor(h, 30, 1, r), "HLO enable: the row fires again");
  j = hlo(h, { { "op", "rows" } });
  check((17 == j.value("count", 0)) && j.contains("rows") && j["rows"].is_array() && !j["rows"].empty(),
        "HLO rows: " + j.dump().substr(0, 80) + "...");
  size_t listed = j.contains("rows") ? j["rows"].size() : 0;
  for (int i = 0; (i < 20) && j.contains("next"); i++) {
    j = hlo(h, { { "op", "rows" }, { "first", j["next"] } });
    listed += j.contains("rows") ? j["rows"].size() : 0;
  }
  check(17 == listed, "all rows are listed, page by page");
  j = hlo(h, { { "op", "stats" } });
  check(j.value("events", 0) > 10 && j.contains("match-us-mean"), "HLO stats: " + j.dump());
  check("error" == hlo(h, { { "op", "dance" } }).value("result", ""), "an unknown command is answered with an error");

  // A library disables a row
  sendTo(h, 52, 0, {});
  sleepMs(200);
  check(!hlo(h, { { "op", "row" }, { "name", "lib" } }).value("enable", true), "a library disables a row");

  // Reload
  cfg["rows"].push_back({ { "name", "added" }, { "class", 46 }, { "action", "send-event" }, { "argument", "0,46,2,,,,-," } });
  {
    std::ofstream out(cfgPath);
    out << cfg.dump(2);
  }
  j = hlo(h, { { "op", "reload" } }, 10000);
  sendTo(h, 46, 1, {});
  check(("ok" == j.value("result", "")) && (18 == j.value("rows", 0)) && waitFor(h, 46, 2, r),
        "reload: a new row works without a restart");
  {
    std::ofstream out(cfgPath);
    out << "{ \"rows\" : [ { \"action\" : \"dance\" } ] }";
  }
  j = hlo(h, { { "op", "reload" } }, 10000);
  sendTo(h, 46, 1, {});
  check(("error" == j.value("result", "")) && waitFor(h, 46, 2, r), "a bad configuration is not loaded: the rows are kept");
  collect(h, 100);

  // How fast
  const int N = 200000;
  auto t0     = std::chrono::steady_clock::now();
  for (int i = 0; i < N; i++) {
    sendTo(h, 200, static_cast<uint16_t>(i & 0xFF), { 1, 2, 3 });
  }
  double writeUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / N;
  json stats     = hlo(h, { { "op", "stats" } }, 30000);
  double total   = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  check(stats.value("events", 0) >= N, "200 000 events are all checked");
  printf("      speed: VSCPWrite %.2f us; %.0f events/s checked against the rows; match %.2f us mean\n",
         writeUs,
         N / total,
         stats.value("match-us-mean", 0.0));

  // The time in the matching thread for each event, with the action
  for (int type : { 1, 7, 9, 11 }) {
    hlo(h, { { "op", "reset-stats" } });
    const int M = 50000;
    for (int i = 0; i < M; i++) {
      sendTo(h, 100, static_cast<uint16_t>(type), { 7 });
    }
    json st;
    for (int i = 0; i < 100; i++) {
      st = hlo(h, { { "op", "stats" } }, 30000);
      if (st.value("events", 0) >= M) {
        break;
      }
    }
    // hlo() above threw away events it did not wait for: read the rest
    size_t got = 0;
    for (;;) {
      vscpEvent ev;
      memset(&ev, 0, sizeof(ev));
      if (CANAL_ERROR_SUCCESS != pRead(h, &ev, 300)) {
        break;
      }
      delete[] ev.pdata;
      got++;
    }
    (void) got;
    const char *what = (1 == type)   ? "send-event, a fixed event"
                       : (7 == type) ? "send-event with fields"
                       : (9 == type) ? "library, a function that does nothing"
                                     : "log";
    check(st.value("fired", 0) >= M, std::string("50 000 events fire a row: ") + what);
    printf("      speed: match and %s: %.2f us an event\n", what, st.value("match-us-mean", 0.0));
  }

  auto sendL = latency(h, 100, 1, {}, 100, 2, 2000);
  auto libL  = latency(h, 100, 3, {}, 20, 3, 2000);
  auto scrL  = latency(h, 100, 5, { 7 }, 100, 4, 2000);
  check((2000 == sendL.size()) && (2000 == libL.size()) && (2000 == scrL.size()), "2000 round trips of each action");
  printf("      speed: event in to event out, send-event: %s\n", fmtLatency(sendL).c_str());
  printf("      speed: event in to event out, library:    %s\n", fmtLatency(libL).c_str());
  printf("      speed: event in to event out, script:     %s\n", fmtLatency(scrL).c_str());

  check(CANAL_ERROR_SUCCESS == pClose(h), "the driver closes");

  // Refused configurations
  std::string libJson = json(actionLib).dump(); // quoted, with JSON escapes
  const std::vector<std::string> bad = {
    "{ \"rows\" : [ { \"action\" : \"dance\" } ] }",
    "{ \"rows\" : [ { \"action\" : \"library\", \"argument\" : \"/no/such/lib.so;fn\" } ] }",
    "{ \"rows\" : [ { \"action\" : \"library\", \"argument\" : " + libJson.substr(0, libJson.size() - 1) +
      ";no_such_function\" } ] }",
    "{ \"scripts\" : [ { \"name\" : \"x\", \"code\" : \"function (\" } ] }",
    "{ \"scripts\" : [ { \"name\" : \"x\", \"file\" : \"/no/such/file.js\" } ] }",
    "{ \"script-timeout\" : \"soon\" }",
    "{ \"rows\" : 5 }",
    "{ not json",
  };
  int refused = 0;
  for (const std::string &b : bad) {
    long hb = pOpen(b.c_str(), reinterpret_cast<const char *>(g_guid));
    if (hb > 0) {
      printf("      not refused: %s\n", b.c_str());
      pClose(hb);
    }
    else {
      refused++;
    }
  }
  check(refused == static_cast<int>(bad.size()), "bad configurations are refused");

  // A configuration with no rows is fine
  long h2 = pOpen("{ }", reinterpret_cast<const char *>(g_guid));
  check((h2 > 0) && (CANAL_ERROR_SUCCESS == pClose(h2)), "no rows: the driver opens and closes");

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
