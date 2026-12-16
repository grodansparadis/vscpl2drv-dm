// dm.cpp
//
// The decision matrix driver: each event from the host is checked against the
// rows, and the rows that match run their actions.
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
#include <ctime>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <canal.h>
#include <vscp-class.h>
#include <vscp-type.h>
#include <vscp.h>

#include <spdlog/async.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include "dm.h"
#include "version.h"
#include "vscpl2drv-dm-action.h"

using json = nlohmann::json;

// The driver's logger is the default spdlog logger of the library. When an
// instance is closed it is replaced by one without sinks, so a later
// instance in the same process can log and set up its own.
static void
releaseLogger(void)
{
  spdlog::drop("logger");
  spdlog::drop("vscpl2drv-dm-idle");
  spdlog::set_default_logger(std::make_shared<spdlog::logger>("vscpl2drv-dm-idle"));
}

static double
nowSeconds(void)
{
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// A boolean, also written as "true"/"false"
static bool
readBool(const json &j, const char *name, bool &value)
{
  if (!j.contains(name)) {
    return true;
  }
  const json &v = j[name];
  if (v.is_boolean()) {
    value = v.get<bool>();
    return true;
  }
  if (v.is_string() && (("true" == v.get<std::string>()) || ("false" == v.get<std::string>()))) {
    value = ("true" == v.get<std::string>());
    return true;
  }
  spdlog::critical("ReadConfig: '{}' must be true or false.", name);
  return false;
}

// A whole number 0-max, also written as a string
static bool
readUnsigned(const json &j, const char *name, uint64_t max, uint64_t &value)
{
  if (!j.contains(name)) {
    return true;
  }
  const json &v = j[name];
  try {
    double d = v.is_string() ? std::stod(v.get<std::string>()) : v.get<double>();
    if ((d >= 0) && (d <= static_cast<double>(max)) && (d == std::floor(d))) {
      value = static_cast<uint64_t>(d);
      return true;
    }
  }
  catch (...) {
  }
  spdlog::critical("ReadConfig: '{}' must be a whole number 0-{}.", name, max);
  return false;
}

static int
logLevel(const std::string &str, int def)
{
  if (str.find("off") != std::string::npos) {
    return spdlog::level::off;
  }
  if (str.find("crit") != std::string::npos) {
    return spdlog::level::critical;
  }
  if (str.find("err") != std::string::npos) {
    return spdlog::level::err;
  }
  if (str.find("warn") != std::string::npos) {
    return spdlog::level::warn;
  }
  if (str.find("info") != std::string::npos) {
    return spdlog::level::info;
  }
  if (str.find("debug") != std::string::npos) {
    return spdlog::level::debug;
  }
  if (str.find("trace") != std::string::npos) {
    return spdlog::level::trace;
  }
  return def;
}

// The levels of the script engine, program runner and libraries
static spdlog::level::level_enum
toSpdlog(int level)
{
  switch (level) {
    case VSCPL2DRV_DM_LOG_DEBUG:
      return spdlog::level::debug;
    case VSCPL2DRV_DM_LOG_WARN:
      return spdlog::level::warn;
    case VSCPL2DRV_DM_LOG_ERROR:
      return spdlog::level::err;
    default:
      return spdlog::level::info;
  }
}

///////////////////////////////////////////////////////////////////////////////
// Shared libraries
//

static void *
openLibrary(const std::string &path, std::string &err)
{
#ifdef _WIN32
  int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
  HMODULE h = LoadLibraryW(w.c_str());
  if (nullptr == h) {
    err = "can not load '" + path + "' (error " + std::to_string(GetLastError()) + ")";
  }
  return reinterpret_cast<void *>(h);
#else
  void *h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (nullptr == h) {
    const char *e = dlerror();
    err           = "can not load '" + path + "': " + (e ? e : "unknown error");
  }
  return h;
#endif
}

static void *
findFunction(void *lib, const std::string &name)
{
#ifdef _WIN32
  return reinterpret_cast<void *>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name.c_str()));
#else
  return dlsym(lib, name.c_str());
#endif
}

static void
closeLibrary(void *lib)
{
#ifdef _WIN32
  FreeLibrary(reinterpret_cast<HMODULE>(lib));
#else
  dlclose(lib);
#endif
}

// The host functions a library gets
static int
hostSend(void *context, const char *event)
{
  std::string err;
  return (context && event && static_cast<CDmDrv *>(context)->sendText(event, err)) ? 0 : -1;
}

static void
hostLog(void *context, int level, const char *text)
{
  if (context && text) {
    static_cast<CDmDrv *>(context)->logText(level, text);
  }
}

static const char *
hostEventJson(const vscpl2drv_dm_event_t *event)
{
  if ((nullptr == event) || (nullptr == event->internal)) {
    return "{}";
  }
  dm::EventContext *ctx = static_cast<dm::EventContext *>(const_cast<void *>(event->internal));
  return ctx->eventJson().c_str();
}

static int
hostEnableRow(void *context, const char *row, int enable)
{
  return (context && row && static_cast<CDmDrv *>(context)->requestEnable(row, 0 != enable)) ? 0 : -1;
}

///////////////////////////////////////////////////////////////////////////////
// Constructor / destructor
//

CDmDrv::CDmDrv(void)
{
  m_bDebug          = false;
  m_maxQueueSize    = DM_MAX_QUEUE;
  m_bHlo            = true;
  m_bMatchOwn       = false;
  m_scriptTimeoutMs = 100;
  m_scriptQueue     = 1000;
  m_programThreads  = 2;
  m_programTimeout  = 60;
  m_programQueue    = 1000;
  memset(m_guid, 0, sizeof(m_guid));

  m_bConsoleLogEnable = true;
  m_consoleLogLevel   = spdlog::level::info;
  m_consoleLogPattern = "[vscpl2drv-dm %c] [%^%l%$] %v";
  m_bFileLogEnable    = false;
  m_fileLogLevel      = spdlog::level::info;
  m_fileLogPattern    = "[vscpl2drv-dm %c] [%^%l%$] %v";
#ifdef _WIN32
  m_fileLogPath = "vscpl2drv-dm.log";
#else
  m_fileLogPath = "/var/log/vscp/vscpl2drv-dm.log";
#endif
  m_fileLogMaxSize  = 5242880;
  m_fileLogMaxFiles = 7;

  m_bQuit           = false;
  m_dropped         = 0;
  m_bControl        = false;
  m_events          = 0;
  m_fired           = 0;
  m_matchSeconds    = 0;
  m_maxMatchSeconds = 0;
  m_started         = 0;
  m_sent            = 0;

  if (nullptr == spdlog::thread_pool()) {
    spdlog::init_thread_pool(8192, 1);
  }
}

CDmDrv::~CDmDrv(void)
{
  close();
  for (auto *q : { &m_receiveQueue, &m_hostQueue }) {
    while (!q->empty()) {
      vscpEvent *pEvent = q->front();
      q->pop_front();
      delete[] pEvent->pdata;
      delete pEvent;
    }
  }
}

///////////////////////////////////////////////////////////////////////////////
// open / close
//

int
CDmDrv::open(const std::string &config, const uint8_t *pguid)
{
  if (nullptr != pguid) {
    memcpy(m_guid, pguid, 16);
  }
  m_guidText     = dm::guidToString(m_guid);
  m_configSource = config;

  json j;
  int rv = loadConfig(config, j);
  if (VSCP_ERROR_SUCCESS != rv) {
    releaseLogger();
    return rv;
  }
  rv = readSettings(j);
  if (VSCP_ERROR_SUCCESS != rv) {
    releaseLogger();
    return rv;
  }

  std::unique_ptr<dmSetup> setup(new dmSetup);
  std::string err;
  if (!buildSetup(j, *setup, err)) {
    spdlog::critical("{}", err);
    freeSetup(*setup);
    releaseLogger();
    return VSCP_ERROR_PARAMETER;
  }
  m_setup = std::move(setup);

  if (!startEngines(err)) {
    spdlog::critical("{}", err);
    stopEngines();
    freeSetup(*m_setup);
    m_setup.reset();
    releaseLogger();
    return VSCP_ERROR_PARAMETER;
  }

  m_started = nowSeconds();
  m_bQuit   = false;
  try {
    m_thread = std::thread(&CDmDrv::worker, this);
  }
  catch (...) {
    spdlog::critical("Unable to start the worker thread.");
    stopEngines();
    freeSetup(*m_setup);
    m_setup.reset();
    releaseLogger();
    return VSCP_ERROR_INIT_FAIL;
  }

  size_t enabled = 0;
  for (const dm::Row &r : m_setup->matrix.rows()) {
    enabled += r.bEnable ? 1 : 0;
  }
  spdlog::info("Decision matrix with {} rows ({} enabled), {} scripts, {} libraries.",
               m_setup->matrix.rows().size(),
               enabled,
               m_setup->units.size(),
               m_setup->libraries.size());
  return VSCP_ERROR_SUCCESS;
}

void
CDmDrv::close(void)
{
  if (!m_thread.joinable()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutexHost);
    m_bQuit = true;
  }
  m_cvHost.notify_all();
  m_thread.join();

  stopEngines();
  if (m_setup) {
    freeSetup(*m_setup);
    m_setup.reset();
  }

  spdlog::info("Driver closed.");
  spdlog::default_logger()->flush();
  releaseLogger();
}

///////////////////////////////////////////////////////////////////////////////
// Configuration
//

int
CDmDrv::loadConfig(const std::string &config, json &j)
{
  std::string str = config;
  str.erase(0, str.find_first_not_of(" \t\r\n"));
  if (str.empty()) {
    spdlog::critical("No configuration given.");
    return VSCP_ERROR_PARAMETER;
  }
  try {
    if ('{' == str[0]) {
      j = json::parse(str);
    }
    else {
      std::ifstream in(str);
      if (!in.is_open()) {
        spdlog::critical("Can not open the configuration file '{}'.", str);
        return VSCP_ERROR_PARAMETER;
      }
      in >> j;
    }
  }
  catch (const std::exception &ex) {
    spdlog::critical("Failed to parse the JSON configuration: {}", ex.what());
    return VSCP_ERROR_PARSING;
  }
  if (!j.is_object()) {
    spdlog::critical("The configuration must be a JSON object.");
    return VSCP_ERROR_PARSING;
  }
  return VSCP_ERROR_SUCCESS;
}

int
CDmDrv::readSettings(const json &j)
{
  if (j.contains("logging") && j["logging"].is_object()) {
    const json &jl = j["logging"];
    readBool(jl, "console-enable-log", m_bConsoleLogEnable);
    if (jl.contains("console-log-level") && jl["console-log-level"].is_string()) {
      m_consoleLogLevel = logLevel(jl["console-log-level"].get<std::string>(), m_consoleLogLevel);
    }
    if (jl.contains("console-pattern") && jl["console-pattern"].is_string()) {
      m_consoleLogPattern = jl["console-pattern"].get<std::string>();
    }
    readBool(jl, "file-enable-log", m_bFileLogEnable);
    if (jl.contains("file-log-level") && jl["file-log-level"].is_string()) {
      m_fileLogLevel = logLevel(jl["file-log-level"].get<std::string>(), m_fileLogLevel);
    }
    if (jl.contains("file-pattern") && jl["file-pattern"].is_string()) {
      m_fileLogPattern = jl["file-pattern"].get<std::string>();
    }
    if (jl.contains("file-path") && jl["file-path"].is_string()) {
      m_fileLogPath = jl["file-path"].get<std::string>();
    }
    uint64_t n = m_fileLogMaxSize;
    if (readUnsigned(jl, "file-max-size", 0xFFFFFFFF, n) && (n > 0)) {
      m_fileLogMaxSize = n;
    }
    n = m_fileLogMaxFiles;
    if (readUnsigned(jl, "file-max-files", 1000, n) && (n > 0)) {
      m_fileLogMaxFiles = n;
    }
  }
  setupLogger();

  if (!readBool(j, "debug", m_bDebug) || !readBool(j, "hlo", m_bHlo) ||
      !readBool(j, "match-own-events", m_bMatchOwn)) {
    return VSCP_ERROR_PARAMETER;
  }
  if (m_bDebug) {
    spdlog::default_logger()->set_level(spdlog::level::debug);
  }

  uint64_t n = m_maxQueueSize;
  if (!readUnsigned(j, "max-queue-size", 10000000, n)) {
    return VSCP_ERROR_PARAMETER;
  }
  m_maxQueueSize = std::max<uint64_t>(n, 1);

  double seconds;
  if (j.contains("script-timeout")) {
    if (!dm::parseSeconds(j["script-timeout"], seconds) || (seconds <= 0) || (seconds > 3600)) {
      spdlog::critical("ReadConfig: 'script-timeout' must be a time like \"100ms\" or \"2s\".");
      return VSCP_ERROR_PARAMETER;
    }
    m_scriptTimeoutMs = std::max<unsigned>(1, static_cast<unsigned>(seconds * 1000 + 0.5));
  }
  n = m_scriptQueue;
  if (!readUnsigned(j, "script-queue", 1000000, n)) {
    return VSCP_ERROR_PARAMETER;
  }
  m_scriptQueue = std::max<uint64_t>(n, 1);

  n = m_programThreads;
  if (!readUnsigned(j, "program-threads", 64, n)) {
    return VSCP_ERROR_PARAMETER;
  }
  m_programThreads = static_cast<unsigned>(std::max<uint64_t>(n, 1));
  if (j.contains("program-timeout")) {
    if (!dm::parseSeconds(j["program-timeout"], m_programTimeout)) {
      spdlog::critical("ReadConfig: 'program-timeout' must be a time like \"30s\" (0: never stopped).");
      return VSCP_ERROR_PARAMETER;
    }
  }
  n = m_programQueue;
  if (!readUnsigned(j, "program-queue", 1000000, n)) {
    return VSCP_ERROR_PARAMETER;
  }
  m_programQueue = std::max<uint64_t>(n, 1);
  return VSCP_ERROR_SUCCESS;
}

// Rows, scripts and libraries: nothing running is changed
bool
CDmDrv::buildSetup(const json &j, dmSetup &setup, std::string &err)
{
  // Stored scripts
  std::vector<std::string> names;
  if (j.contains("scripts")) {
    if (!j["scripts"].is_array()) {
      err = "'scripts' must be an array";
      return false;
    }
    for (const json &js : j["scripts"]) {
      if (!js.is_object() || !js.contains("name") || !js["name"].is_string() ||
          js["name"].get<std::string>().empty()) {
        err = "a script needs a 'name'";
        return false;
      }
      dm::ScriptUnit u;
      u.name = js["name"].get<std::string>();
      if (std::find(names.begin(), names.end(), u.name) != names.end()) {
        err = "two scripts are named '" + u.name + "'";
        return false;
      }
      if (js.contains("code") && js["code"].is_string()) {
        u.code = js["code"].get<std::string>();
      }
      else if (js.contains("code") && js["code"].is_array()) {
        // Lines, easier to write in JSON
        for (const json &line : js["code"]) {
          u.code += line.is_string() ? line.get<std::string>() : line.dump();
          u.code += "\n";
        }
      }
      else if (js.contains("file") && js["file"].is_string()) {
        std::ifstream in(js["file"].get<std::string>(), std::ios::binary);
        if (!in.is_open()) {
          err = "script '" + u.name + "': can not read '" + js["file"].get<std::string>() + "'";
          return false;
        }
        std::stringstream ss;
        ss << in.rdbuf();
        u.code = ss.str();
      }
      else {
        err = "script '" + u.name + "' needs 'code' or 'file'";
        return false;
      }
      names.push_back(u.name);
      setup.units.push_back(u);
    }
  }

  if (!setup.matrix.load(j.contains("rows") ? j["rows"] : json(), names, err)) {
    return false;
  }

  std::vector<dm::Row> &rows = setup.matrix.rows();
  setup.rowFunctions.assign(rows.size(), nullptr);
  setup.rowEvents.assign(rows.size(), dmSetup::constEvent());
  for (size_t i = 0; i < rows.size(); i++) {
    dm::Row &r = rows[i];
    if ((dm::ActionType::SCRIPT == r.action) && (r.scriptId < 0)) {
      // The row's own code
      dm::ScriptUnit u;
      u.name = "row " + r.name;
      u.code = r.argument;
      setup.units.push_back(u);
      r.scriptId = static_cast<int>(setup.units.size() - 1);
    }
    if ((dm::ActionType::SEND_EVENT == r.action) && r.tmpl.isConstant()) {
      dmSetup::constEvent &ce = setup.rowEvents[i];
      if (!dm::parseEvent(r.argument, m_guid, ce.ev, err, &ce.bDated)) {
        err = "row '" + r.name + "': send-event: " + err;
        return false;
      }
      if (ce.ev.pdata) {
        ce.data.assign(ce.ev.pdata, ce.ev.pdata + ce.ev.sizeData);
        delete[] ce.ev.pdata;
        ce.ev.pdata = nullptr;
      }
      ce.bUsed = true;
    }
    if (dm::ActionType::LIBRARY == r.action) {
      void *lib = nullptr;
      auto it   = setup.libraries.find(r.target);
      if (it != setup.libraries.end()) {
        lib = it->second;
      }
      else {
        lib = openLibrary(r.target, err);
        if (nullptr == lib) {
          err = "row '" + r.name + "': " + err;
          return false;
        }
        setup.libraries[r.target] = lib;
      }
      void *fn = findFunction(lib, r.function);
      if (nullptr == fn) {
        err = "row '" + r.name + "': '" + r.target + "' has no function '" + r.function + "'";
        return false;
      }
      setup.rowFunctions[i] = fn;
    }
  }
  return true;
}

void
CDmDrv::freeSetup(dmSetup &setup)
{
  for (auto &kv : setup.libraries) {
    closeLibrary(kv.second);
  }
  setup.libraries.clear();
  setup.rowFunctions.clear();
}

bool
CDmDrv::startEngines(std::string &err)
{
  {
    std::lock_guard<std::mutex> lock(m_mutexControl);
    m_rowNames.clear();
    for (const dm::Row &r : m_setup->matrix.rows()) {
      m_rowNames.insert(r.name);
    }
  }

  auto logFn = [this](int level, const std::string &text) { logText(level, text); };
  if (!m_setup->units.empty()) {
    dm::ScriptHost host;
    host.log       = logFn;
    host.send      = [this](const std::string &text, std::string &e) { return sendText(text, e); };
    host.enableRow = [this](const std::string &row, bool b) { return requestEnable(row, b); };
    host.driverGuid = m_guidText;
    if (!m_scripts.start(m_setup->units, host, m_scriptTimeoutMs, m_scriptQueue, err)) {
      return false;
    }
  }

  bool bPrograms = false;
  for (const dm::Row &r : m_setup->matrix.rows()) {
    bPrograms |= (dm::ActionType::PROGRAM == r.action);
  }
  if (bPrograms && !m_programs.start(m_programThreads, m_programTimeout, m_programQueue, logFn)) {
    err = "can not start the program threads";
    return false;
  }
  return true;
}

void
CDmDrv::stopEngines(void)
{
  m_scripts.stop();
  m_programs.stop();
}

///////////////////////////////////////////////////////////////////////////////
// setupLogger
//

void
CDmDrv::setupLogger(void)
{
  std::vector<spdlog::sink_ptr> sinks;

  auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
  console_sink->set_level(m_bConsoleLogEnable ? static_cast<spdlog::level::level_enum>(m_consoleLogLevel)
                                              : spdlog::level::off);
  console_sink->set_pattern(m_consoleLogPattern);
  sinks.push_back(console_sink);

  // The file sink only when it is used: creating it creates the file
  if (m_bFileLogEnable) {
    try {
      auto file_sink =
        std::make_shared<spdlog::sinks::rotating_file_sink_mt>(m_fileLogPath, m_fileLogMaxSize, m_fileLogMaxFiles);
      file_sink->set_level(static_cast<spdlog::level::level_enum>(m_fileLogLevel));
      file_sink->set_pattern(m_fileLogPattern);
      sinks.push_back(file_sink);
    }
    catch (const std::exception &ex) {
      console_sink->set_level(spdlog::level::info);
      fprintf(stderr, "[vscpl2drv-dm] Can not open the log file '%s': %s\n", m_fileLogPath.c_str(), ex.what());
    }
  }

  auto logger = std::make_shared<spdlog::async_logger>("logger",
                                                       sinks.begin(),
                                                       sinks.end(),
                                                       spdlog::thread_pool(),
                                                       spdlog::async_overflow_policy::block);
  logger->set_level(spdlog::level::trace);
  spdlog::drop("logger");
  spdlog::register_logger(logger);
  spdlog::set_default_logger(logger);
  spdlog::flush_every(std::chrono::seconds(5));
}

void
CDmDrv::logText(int level, const std::string &text)
{
  spdlog::log(toSpdlog(level), "{}", text);
}

///////////////////////////////////////////////////////////////////////////////
// eventFromHost / worker
//

void
CDmDrv::eventFromHost(const vscpEvent *pEvent)
{
  vscpEvent *pCopy = new vscpEvent;
  *pCopy           = *pEvent;
  pCopy->pdata     = nullptr;
  if (pEvent->pdata && pEvent->sizeData) {
    pCopy->pdata = new uint8_t[pEvent->sizeData];
    memcpy(pCopy->pdata, pEvent->pdata, pEvent->sizeData);
  }
  else {
    pCopy->sizeData = 0;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutexHost);
    if (m_hostQueue.size() < m_maxQueueSize) {
      m_hostQueue.push_back(pCopy);
      pCopy = nullptr;
    }
    else {
      m_dropped++;
    }
  }
  if (pCopy) {
    delete[] pCopy->pdata;
    delete pCopy;
    return;
  }
  m_cvHost.notify_one();
}

void
CDmDrv::worker(void)
{
  for (;;) {
    std::deque<vscpEvent *> events;
    bool bQuit;
    {
      std::unique_lock<std::mutex> lock(m_mutexHost);
      m_cvHost.wait_for(lock, std::chrono::milliseconds(200), [this] {
        return m_bQuit || !m_hostQueue.empty() || m_bControl;
      });
      events.swap(m_hostQueue);
      bQuit = m_bQuit;
    }
    if (m_bControl) {
      applyControl();
    }
    for (vscpEvent *pEvent : events) {
      if (!bQuit) {
        handleHostEvent(pEvent);
      }
      delete[] pEvent->pdata;
      delete pEvent;
    }
    if (bQuit) {
      break;
    }
    if (m_dropped) {
      uint64_t n;
      {
        std::lock_guard<std::mutex> lock(m_mutexHost);
        n         = m_dropped;
        m_dropped = 0;
      }
      spdlog::warn("{} events were dropped: the driver could not keep up.", n);
    }
  }
}

// Enable/disable asked for by scripts and libraries
bool
CDmDrv::requestEnable(const std::string &row, bool bEnable)
{
  {
    std::lock_guard<std::mutex> lock(m_mutexControl);
    if (!m_rowNames.count(row)) {
      return false;
    }
    m_control.emplace_back(row, bEnable);
    m_bControl = true;
  }
  {
    // Wake the worker
    std::lock_guard<std::mutex> lock(m_mutexHost);
  }
  m_cvHost.notify_one();
  return true;
}

void
CDmDrv::applyControl(void)
{
  std::vector<std::pair<std::string, bool>> list;
  {
    std::lock_guard<std::mutex> lock(m_mutexControl);
    list.swap(m_control);
    m_bControl = false;
  }
  for (const auto &c : list) {
    dm::Row *r = m_setup->matrix.find(c.first);
    if (r && (r->bEnable != c.second)) {
      r->bEnable = c.second;
      spdlog::info("Row '{}' {}.", c.first, c.second ? "enabled" : "disabled");
    }
  }
}

void
CDmDrv::handleHostEvent(const vscpEvent *pEvent)
{
  if (m_bHlo && (VSCP_CLASS2_HLO == pEvent->vscp_class) && (VSCP2_TYPE_HLO_COMMAND == pEvent->vscp_type) &&
      pEvent->pdata && (pEvent->sizeData >= 17) && (0 == memcmp(pEvent->pdata, m_guid, 16))) {
    handleHlo(pEvent);
    return;
  }
  if (!m_bMatchOwn && (0 == memcmp(pEvent->GUID, m_guid, 16))) {
    return;
  }
  if (m_bControl) {
    applyControl();
  }

  auto t0 = std::chrono::steady_clock::now();
  dm::EventContext ctx;
  ctx.pev = pEvent;
  ctx.now = nowSeconds();
  m_fired += m_setup->matrix.match(ctx, [this](dm::Row &r, dm::EventContext &c) { fire(r, c); });
  double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  m_events++;
  m_matchSeconds += t;
  m_maxMatchSeconds = std::max(m_maxMatchSeconds, t);
}

void
CDmDrv::countError(dm::Row &r, const std::string &text)
{
  r.errors++;
  // The first errors, then now and then: a busy row must not fill the log
  if ((r.errors <= 3) || (0 == (r.errors % 1000))) {
    spdlog::error("Row '{}': {} ({} errors)", r.name, text, r.errors);
  }
}

///////////////////////////////////////////////////////////////////////////////
// fire: run a row's action
//

void
CDmDrv::fire(dm::Row &r, dm::EventContext &ctx)
{
  if (m_bDebug) {
    spdlog::debug("Row '{}' fired: class {}, type {} from {}",
                  r.name,
                  ctx.pev->vscp_class,
                  ctx.pev->vscp_type,
                  dm::guidToString(ctx.pev->GUID));
  }
  switch (r.action) {

    case dm::ActionType::SEND_EVENT: {
      size_t idx = static_cast<size_t>(&r - &m_setup->matrix.rows()[0]);
      const dmSetup::constEvent &ce = m_setup->rowEvents[idx];
      if (r.bForward || ce.bUsed) {
        // The event as it came, or the fixed event: only copied
        const vscpEvent *src = r.bForward ? ctx.pev : &ce.ev;
        vscpEvent *pev       = new vscpEvent;
        *pev                 = *src;
        pev->pdata           = nullptr;
        size_t size          = r.bForward ? (ctx.pev->pdata ? ctx.pev->sizeData : 0) : ce.data.size();
        pev->sizeData        = static_cast<uint16_t>(size);
        if (size) {
          pev->pdata = new uint8_t[size];
          memcpy(pev->pdata, r.bForward ? ctx.pev->pdata : ce.data.data(), size);
        }
        if (!r.bForward && !ce.bDated) {
          uint16_t head = pev->head;
          dm::stampNow(*pev);
          pev->head = head;
        }
        addToReceiveQueue(pev);
        return;
      }
      std::string text = dm::expand(r.tmpl, ctx, r.name, m_guid);
      vscpEvent ev;
      std::string err;
      if (!dm::parseEvent(text, m_guid, ev, err)) {
        countError(r, "send-event: " + err + " in '" + text + "'");
        return;
      }
      vscpEvent *pev = new vscpEvent;
      *pev           = ev;
      addToReceiveQueue(pev);
    } break;

    case dm::ActionType::LOG:
      spdlog::info("[{}] {}", r.name, dm::expand(r.tmpl, ctx, r.name, m_guid));
      break;

    case dm::ActionType::PROGRAM: {
      dm::ProgramJob job;
      job.row = r.name;
      for (const dm::Template &t : r.argv) {
        job.argv.push_back(dm::expand(t, ctx, r.name, m_guid));
      }
      const vscpEvent *pev = ctx.pev;
      job.env.emplace_back("VSCP_ROW", r.name);
      job.env.emplace_back("VSCP_EVENT", ctx.eventString());
      job.env.emplace_back("VSCP_EVENT_JSON", ctx.eventJson());
      job.env.emplace_back("VSCP_CLASS", std::to_string(pev->vscp_class));
      job.env.emplace_back("VSCP_TYPE", std::to_string(pev->vscp_type));
      job.env.emplace_back("VSCP_GUID", dm::guidToString(pev->GUID));
      job.env.emplace_back("VSCP_DRIVER_GUID", m_guidText);
      const measurement *m = ctx.measurementOf();
      if (m) {
        char buf[40];
        snprintf(buf, sizeof(buf), "%.10g", m->value);
        job.env.emplace_back("VSCP_VALUE", buf);
        job.env.emplace_back("VSCP_UNIT", std::to_string(m->unit));
        job.env.emplace_back("VSCP_SENSOR_INDEX", std::to_string(m->sensorIndex));
      }
      if (!m_programs.post(std::move(job))) {
        countError(r, "program: the queue is full, the program is not run");
      }
    } break;

    case dm::ActionType::LIBRARY: {
      size_t idx = static_cast<size_t>(&r - &m_setup->matrix.rows()[0]);
      auto fn    = reinterpret_cast<vscpl2drv_dm_action_fn>(m_setup->rowFunctions[idx]);
      if (nullptr == fn) {
        return;
      }
      const vscpEvent *pev = ctx.pev;
      std::string dt       = dm::eventDateTime(pev);
      vscpl2drv_dm_event_t e;
      memset(&e, 0, sizeof(e));
      e.version    = VSCPL2DRV_DM_ACTION_VERSION;
      e.head       = pev->head;
      e.priority   = static_cast<uint8_t>((pev->head & VSCP_HEADER_PRIORITY_MASK) >> 5);
      e.vscp_class = pev->vscp_class;
      e.vscp_type  = pev->vscp_type;
      e.obid       = pev->obid;
      e.timestamp  = ((pev->head & VSCP_HEADER16_FRAME_VERSION_MASK) == VSCP_HEADER16_FRAME_VERSION_UNIX_NS)
                       ? static_cast<uint32_t>(pev->timestamp_ns / 1000)
                       : pev->timestamp;
      e.datetime   = dt.c_str();
      memcpy(e.guid, pev->GUID, 16);
      e.size_data = pev->pdata ? pev->sizeData : 0;
      e.data      = pev->pdata;
      const measurement *m = ctx.measurementOf();
      if (m) {
        e.has_value    = 1;
        e.value        = m->value;
        e.unit         = m->unit;
        e.sensor_index = m->sensorIndex;
        e.index        = m->index;
        e.zone         = m->zone;
        e.subzone      = m->subzone;
      }
      e.row      = r.name.c_str();
      e.internal = &ctx;

      vscpl2drv_dm_host_t host;
      memset(&host, 0, sizeof(host));
      host.version    = VSCPL2DRV_DM_ACTION_VERSION;
      host.context    = this;
      host.send       = hostSend;
      host.log        = hostLog;
      host.enable_row = hostEnableRow;
      host.event_json = hostEventJson;

      std::string arg = dm::expand(r.tmpl, ctx, r.name, m_guid);
      int rv          = fn(&e, arg.c_str(), &host);
      if (0 != rv) {
        countError(r, "library: " + r.function + " returned " + std::to_string(rv));
      }
    } break;

    case dm::ActionType::SCRIPT: {
      dm::ScriptJob job;
      job.unit      = r.scriptId;
      job.row       = r.name;
      job.argument  = dm::expand(r.tmpl, ctx, r.name, m_guid);
      job.eventJson = ctx.eventJson();
      if (!m_scripts.post(std::move(job))) {
        countError(r, "script: the queue is full, the script is not run");
      }
    } break;
  }
}

///////////////////////////////////////////////////////////////////////////////
// Events from actions
//

bool
CDmDrv::sendText(const std::string &text, std::string &err)
{
  vscpEvent ev;
  if (!dm::parseEvent(text, m_guid, ev, err)) {
    return false;
  }
  vscpEvent *pev = new vscpEvent;
  *pev           = ev;
  addToReceiveQueue(pev);
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// HLO
//
// CLASS2.HLO command: bytes 0-15 the GUID of the driver, byte 16 the type
// (0x20: JSON, not encrypted), then the command. The answer is a CLASS2.HLO
// response.
//

static std::string
actionName(dm::ActionType a)
{
  switch (a) {
    case dm::ActionType::SEND_EVENT:
      return "send-event";
    case dm::ActionType::LOG:
      return "log";
    case dm::ActionType::PROGRAM:
      return "program";
    case dm::ActionType::LIBRARY:
      return "library";
    case dm::ActionType::SCRIPT:
      return "script";
  }
  return "";
}

json
CDmDrv::hloCommand(const json &cmd)
{
  json r;
  if (!cmd.is_object() || !cmd.contains("op") || !cmd["op"].is_string()) {
    return { { "result", "error" }, { "error", "a command is { \"op\" : \"...\" }: try \"help\"" } };
  }
  std::string op = cmd["op"].get<std::string>();
  r["op"]        = op;
  r["result"]    = "ok";

  if ("help" == op) {
    r["ops"] = { "rows", "row", "enable", "disable", "stats", "reset-stats", "reload" };
    return r;
  }
  if ("rows" == op) {
    // As many rows as fit, from "first"
    size_t first = 0;
    if (cmd.contains("first") && cmd["first"].is_number_integer() && (cmd["first"].get<int64_t>() > 0)) {
      first = static_cast<size_t>(cmd["first"].get<int64_t>());
    }
    const std::vector<dm::Row> &rows = m_setup->matrix.rows();
    json a                           = json::array();
    r["count"]                       = rows.size();
    size_t i                         = first;
    for (; i < rows.size(); i++) {
      json row = { { "name", rows[i].name }, { "enable", rows[i].bEnable }, { "fired", rows[i].fired } };
      a.push_back(row);
      r["rows"] = a;
      if (r.dump().size() > HLO_MAX_PAYLOAD - 16) {
        a.erase(a.size() - 1);
        break;
      }
    }
    r["rows"] = a;
    if (i < rows.size()) {
      r["next"] = i;
    }
    return r;
  }
  if (("row" == op) || ("enable" == op) || ("disable" == op)) {
    if (!cmd.contains("name") || !cmd["name"].is_string()) {
      return { { "op", op }, { "result", "error" }, { "error", "give the row's \"name\"" } };
    }
    dm::Row *row = m_setup->matrix.find(cmd["name"].get<std::string>());
    if (nullptr == row) {
      return { { "op", op }, { "result", "error" }, { "error", "no such row" } };
    }
    if ("enable" == op) {
      row->bEnable = true;
      spdlog::info("Row '{}' enabled.", row->name);
    }
    else if ("disable" == op) {
      row->bEnable = false;
      spdlog::info("Row '{}' disabled.", row->name);
    }
    r["name"]    = row->name;
    r["enable"]  = row->bEnable;
    r["action"]  = actionName(row->action);
    r["matches"] = row->matches;
    r["fired"]   = row->fired;
    r["errors"]  = row->errors;
    if (row->lastFired > 0) {
      r["last-fired"] = std::round(row->lastFired * 1000) / 1000;
    }
    return r;
  }
  if ("stats" == op) {
    r["events"] = m_events;
    r["fired"]  = m_fired;
    r["sent"]   = m_sent.load();
    if (m_events) {
      r["match-us-mean"] = std::round(m_matchSeconds / m_events * 1e7) / 10;
    }
    r["match-us-max"]     = std::round(m_maxMatchSeconds * 1e7) / 10;
    r["script-runs"]      = m_scripts.runs();
    r["script-errors"]    = m_scripts.failures();
    r["programs-started"] = m_programs.started();
    r["program-errors"]   = m_programs.failures();
    r["uptime"]           = std::round(nowSeconds() - m_started);
    return r;
  }
  if ("reset-stats" == op) {
    m_events = m_fired = 0;
    m_matchSeconds = m_maxMatchSeconds = 0;
    for (dm::Row &row : m_setup->matrix.rows()) {
      row.matches = row.fired = row.errors = 0;
    }
    return r;
  }
  if ("reload" == op) {
    std::string err;
    if (!reload(err)) {
      return { { "op", op }, { "result", "error" }, { "error", err } };
    }
    r["rows"] = m_setup->matrix.rows().size();
    return r;
  }
  return { { "op", op }, { "result", "error" }, { "error", "unknown op: try \"help\"" } };
}

void
CDmDrv::handleHlo(const vscpEvent *pEvent)
{
  json reply;
  if (0x20 != pEvent->pdata[16]) {
    reply = { { "result", "error" }, { "error", "only unencrypted JSON (type byte 0x20) is understood" } };
  }
  else {
    std::string text(reinterpret_cast<const char *>(pEvent->pdata) + 17, pEvent->sizeData - 17);
    while (!text.empty() && ('\0' == text.back())) {
      text.pop_back();
    }
    try {
      reply = hloCommand(json::parse(text));
    }
    catch (const std::exception &ex) {
      reply = { { "result", "error" }, { "error", std::string("bad JSON: ") + ex.what() } };
    }
  }
  std::string out = reply.dump();
  if (out.length() > HLO_MAX_PAYLOAD) {
    out = json({ { "result", "error" }, { "error", "the answer is too long" } }).dump();
  }

  vscpEvent *pev = new vscpEvent;
  memset(pev, 0, sizeof(vscpEvent));
  pev->head       = VSCP_PRIORITY_NORMAL;
  pev->vscp_class = VSCP_CLASS2_HLO;
  pev->vscp_type  = VSCP2_TYPE_HLO_RESPONSE;
  memcpy(pev->GUID, m_guid, 16);
  dm::stampNow(*pev);
  pev->sizeData = static_cast<uint16_t>(17 + out.length());
  pev->pdata    = new uint8_t[pev->sizeData];
  memcpy(pev->pdata, pEvent->GUID, 16);
  pev->pdata[16] = 0x20;
  memcpy(pev->pdata + 17, out.data(), out.length());
  spdlog::debug("HLO answer: {}", out);
  addToReceiveQueue(pev);
}

// Read the configuration again: the rows and scripts are replaced only if
// all of it is good
bool
CDmDrv::reload(std::string &err)
{
  json j;
  if (VSCP_ERROR_SUCCESS != loadConfig(m_configSource, j)) {
    err = "the configuration can not be read: see the log";
    return false;
  }
  std::unique_ptr<dmSetup> setup(new dmSetup);
  if (!buildSetup(j, *setup, err)) {
    freeSetup(*setup);
    return false;
  }

  // Counters and states stay with rows of the same name
  for (dm::Row &nr : setup->matrix.rows()) {
    dm::Row *old = m_setup->matrix.find(nr.name);
    if (old) {
      nr.matches   = old->matches;
      nr.fired     = old->fired;
      nr.errors    = old->errors;
      nr.lastFired = old->lastFired;
    }
  }

  stopEngines();
  std::swap(m_setup, setup);
  if (!startEngines(err)) {
    // Back to the old rows
    stopEngines();
    std::swap(m_setup, setup);
    std::string e2;
    startEngines(e2);
    freeSetup(*setup);
    return false;
  }
  freeSetup(*setup);
  spdlog::info("Reloaded: {} rows, {} scripts.", m_setup->matrix.rows().size(), m_setup->units.size());
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// addToReceiveQueue / readEvent
//

void
CDmDrv::addToReceiveQueue(vscpEvent *pEvent)
{
  {
    std::lock_guard<std::mutex> lock(m_mutexReceive);
    if (m_receiveQueue.size() >= m_maxQueueSize) {
      spdlog::warn("The queue to the host is full ({} events): an event is dropped.", m_receiveQueue.size());
      delete[] pEvent->pdata;
      delete pEvent;
      return;
    }
    m_receiveQueue.push_back(pEvent);
  }
  m_sent++;
  m_cvReceive.notify_one();
}

int
CDmDrv::readEvent(vscpEvent *pEvent, unsigned long timeout)
{
  std::unique_lock<std::mutex> lock(m_mutexReceive);
  if (!m_cvReceive.wait_for(lock, std::chrono::milliseconds(timeout), [this] { return !m_receiveQueue.empty(); })) {
    return CANAL_ERROR_TIMEOUT;
  }
  vscpEvent *pLocal = m_receiveQueue.front();
  m_receiveQueue.pop_front();
  lock.unlock();

  // The caller's event gets the data buffer
  *pEvent = *pLocal;
  delete pLocal;
  return CANAL_ERROR_SUCCESS;
}
