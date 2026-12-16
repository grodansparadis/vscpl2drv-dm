// jsengine.cpp
//
// Runs the JavaScript (JerryScript) actions in a thread of their own.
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
#include <cstdlib>
#include <cstring>

#include <jerryscript.h>

#include "jsengine.h"

// The levels of spdlog
#define LOG_DEBUG 1
#define LOG_INFO  2
#define LOG_WARN  3
#define LOG_ERROR 4

///////////////////////////////////////////////////////////////////////////////
// The JerryScript context of each thread (the port functions)
//

static thread_local jerry_context_t *t_context = nullptr;
static thread_local std::chrono::steady_clock::time_point t_deadline;
static thread_local dm::ScriptEngine *t_engine = nullptr;
static thread_local const dm::ScriptHost *t_host = nullptr;

extern "C" size_t
jerry_port_context_alloc(size_t context_size)
{
  size_t total = context_size + JERRY_GLOBAL_HEAP_SIZE * 1024;
  t_context    = static_cast<jerry_context_t *>(malloc(total));
  return total;
}

extern "C" jerry_context_t *
jerry_port_context_get(void)
{
  return t_context;
}

extern "C" void
jerry_port_context_free(void)
{
  free(t_context);
  t_context = nullptr;
}

namespace dm {

static std::string
toText(jerry_value_t v)
{
  jerry_value_t s = jerry_value_to_string(v);
  if (jerry_value_is_exception(s)) {
    jerry_value_free(s);
    return "";
  }
  jerry_size_t n = jerry_string_size(s, JERRY_ENCODING_UTF8);
  std::string out(n, '\0');
  if (n) {
    jerry_string_to_buffer(s, JERRY_ENCODING_UTF8, reinterpret_cast<jerry_char_t *>(&out[0]), n);
  }
  jerry_value_free(s);
  return out;
}

static std::string
exceptionText(jerry_value_t v)
{
  jerry_value_t e = jerry_exception_value(v, false);
  std::string s   = toText(e);
  jerry_value_free(e);
  return s;
}

static jerry_value_t
haltCheck(void *)
{
  if (std::chrono::steady_clock::now() > t_deadline) {
    return jerry_string_sz("the script ran too long");
  }
  return jerry_undefined();
}

static std::string
joinArgs(const jerry_value_t args[], jerry_length_t argc)
{
  std::string text;
  for (jerry_length_t i = 0; i < argc; i++) {
    if (i) {
      text += ' ';
    }
    if (jerry_value_is_object(args[i]) && !jerry_value_is_function(args[i])) {
      jerry_value_t s = jerry_json_stringify(args[i]);
      text += jerry_value_is_exception(s) ? toText(args[i]) : toText(s);
      jerry_value_free(s);
    }
    else {
      text += toText(args[i]);
    }
  }
  return text;
}

static jerry_value_t
logAt(int level, const jerry_value_t args[], jerry_length_t argc)
{
  if (t_host && t_host->log) {
    t_host->log(level, joinArgs(args, argc));
  }
  return jerry_undefined();
}

static jerry_value_t
jsLog(const jerry_call_info_t *, const jerry_value_t args[], const jerry_length_t argc)
{
  return logAt(LOG_INFO, args, argc);
}

static jerry_value_t
jsDebug(const jerry_call_info_t *, const jerry_value_t args[], const jerry_length_t argc)
{
  return logAt(LOG_DEBUG, args, argc);
}

static jerry_value_t
jsWarn(const jerry_call_info_t *, const jerry_value_t args[], const jerry_length_t argc)
{
  return logAt(LOG_WARN, args, argc);
}

static jerry_value_t
jsError(const jerry_call_info_t *, const jerry_value_t args[], const jerry_length_t argc)
{
  return logAt(LOG_ERROR, args, argc);
}

// vscp.send(event): an object { class, type, data, ... } or an event string
static jerry_value_t
jsSend(const jerry_call_info_t *, const jerry_value_t args[], const jerry_length_t argc)
{
  if ((argc < 1) || !t_host || !t_host->send) {
    return jerry_throw_sz(JERRY_ERROR_TYPE, "vscp.send needs an event");
  }
  std::string text;
  if (jerry_value_is_object(args[0])) {
    jerry_value_t s = jerry_json_stringify(args[0]);
    if (jerry_value_is_exception(s)) {
      return s;
    }
    text = toText(s);
    jerry_value_free(s);
  }
  else {
    text = toText(args[0]);
  }
  std::string err;
  if (!t_host->send(text, err)) {
    if (t_host->log) {
      t_host->log(LOG_ERROR, "vscp.send: " + err);
    }
    return jerry_boolean(false);
  }
  return jerry_boolean(true);
}

// vscp.enableRow(name, enable)
static jerry_value_t
jsEnableRow(const jerry_call_info_t *, const jerry_value_t args[], const jerry_length_t argc)
{
  if ((argc < 1) || !t_host || !t_host->enableRow) {
    return jerry_throw_sz(JERRY_ERROR_TYPE, "vscp.enableRow needs a row name");
  }
  bool bEnable = (argc < 2) || jerry_value_to_boolean(args[1]);
  return jerry_boolean(t_host->enableRow(toText(args[0]), bEnable));
}

static void
setFunction(jerry_value_t obj, const char *name, jerry_external_handler_t fn)
{
  jerry_value_t f = jerry_function_external(fn);
  jerry_value_free(jerry_object_set_sz(obj, name, f));
  jerry_value_free(f);
}

static void
setString(jerry_value_t obj, const char *name, const std::string &value)
{
  jerry_value_t v =
    jerry_string(reinterpret_cast<const jerry_char_t *>(value.data()), static_cast<jerry_size_t>(value.size()), JERRY_ENCODING_UTF8);
  jerry_value_free(jerry_object_set_sz(obj, name, v));
  jerry_value_free(v);
}

///////////////////////////////////////////////////////////////////////////////
// ScriptEngine
//

ScriptEngine::~ScriptEngine(void)
{
  stop();
}

bool
ScriptEngine::start(const std::vector<ScriptUnit> &units,
                    const ScriptHost &host,
                    unsigned timeoutMs,
                    size_t maxQueue,
                    std::string &err)
{
  stop();
  m_units     = units;
  m_host      = host;
  m_timeoutMs = timeoutMs ? timeoutMs : 1;
  m_maxQueue  = maxQueue ? maxQueue : 1;
  m_bQuit     = false;
  m_bStarted  = false;
  m_startError.clear();
  m_runs = m_failures = m_dropped = 0;

  try {
    m_thread = std::thread(&ScriptEngine::worker, this);
  }
  catch (...) {
    err = "can not start the script thread";
    return false;
  }

  // The scripts are compiled in the thread: wait for the result
  std::unique_lock<std::mutex> lock(m_mutexStart);
  m_cvStart.wait(lock, [this] { return m_bStarted; });
  if (!m_startError.empty()) {
    err = m_startError;
    lock.unlock();
    m_thread.join();
    return false;
  }
  return true;
}

void
ScriptEngine::stop(void)
{
  if (!m_thread.joinable()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bQuit = true;
  }
  m_cv.notify_all();
  m_thread.join();
}

bool
ScriptEngine::post(ScriptJob &&job)
{
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_queue.size() >= m_maxQueue) {
      m_dropped++;
      return false;
    }
    m_queue.push_back(std::move(job));
  }
  m_cv.notify_one();
  return true;
}

void
ScriptEngine::drain(void)
{
  std::unique_lock<std::mutex> lock(m_mutex);
  m_cvIdle.wait_for(lock, std::chrono::seconds(30), [this] { return m_queue.empty() && !m_bBusy; });
}

// In the thread: make the context and compile the scripts
bool
ScriptEngine::init(std::string &err)
{
  jerry_init(JERRY_INIT_EMPTY);
  jerry_halt_handler(256, haltCheck, nullptr);

  jerry_value_t global = jerry_current_realm();
  jerry_value_t vscp   = jerry_object();
  setFunction(vscp, "log", jsLog);
  setFunction(vscp, "debug", jsDebug);
  setFunction(vscp, "info", jsLog);
  setFunction(vscp, "warn", jsWarn);
  setFunction(vscp, "error", jsError);
  setFunction(vscp, "send", jsSend);
  setFunction(vscp, "enableRow", jsEnableRow);
  setString(vscp, "guid", m_host.driverGuid);
  jerry_value_free(jerry_object_set_sz(global, "vscp", vscp));
  m_vscp = vscp;

  // console.log too, for scripts written for other engines
  jerry_value_t console = jerry_object();
  setFunction(console, "log", jsLog);
  setFunction(console, "info", jsLog);
  setFunction(console, "debug", jsDebug);
  setFunction(console, "warn", jsWarn);
  setFunction(console, "error", jsError);
  jerry_value_free(jerry_object_set_sz(global, "console", console));
  jerry_value_free(console);
  jerry_value_free(global);

  for (const ScriptUnit &u : m_units) {
    jerry_parse_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.options     = JERRY_PARSE_HAS_SOURCE_NAME;
    opts.source_name = jerry_string_sz(u.name.c_str());
    jerry_value_t code =
      jerry_parse(reinterpret_cast<const jerry_char_t *>(u.code.data()), u.code.size(), &opts);
    jerry_value_free(opts.source_name);
    if (jerry_value_is_exception(code)) {
      err = "script '" + u.name + "': " + exceptionText(code);
      jerry_value_free(code);
      return false;
    }
    m_compiled.push_back(code);
    m_states.push_back(jerry_object());
  }
  return true;
}

void
ScriptEngine::runJob(const ScriptJob &job)
{
  if ((job.unit < 0) || (static_cast<size_t>(job.unit) >= m_compiled.size())) {
    return;
  }
  jerry_value_t global = jerry_current_realm();

  jerry_value_t ev = jerry_json_parse(reinterpret_cast<const jerry_char_t *>(job.eventJson.data()), job.eventJson.size());
  if (jerry_value_is_exception(ev)) {
    jerry_value_free(ev);
    ev = jerry_object();
  }
  jerry_value_free(jerry_object_set_sz(global, "event", ev));
  jerry_value_free(jerry_object_set_sz(m_vscp, "event", ev));
  jerry_value_free(ev);
  setString(m_vscp, "row", job.row);
  setString(m_vscp, "argument", job.argument);
  jerry_value_free(jerry_object_set_sz(m_vscp, "state", m_states[job.unit]));

  t_deadline     = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_timeoutMs);
  jerry_value_t r = jerry_run(m_compiled[job.unit]);
  m_runs++;
  if (jerry_value_is_exception(r)) {
    m_failures++;
    if (m_host.log) {
      m_host.log(LOG_ERROR, "script '" + m_units[job.unit].name + "' (row '" + job.row + "'): " + exceptionText(r));
    }
  }
  jerry_value_free(r);
  jerry_value_free(global);
}

void
ScriptEngine::worker(void)
{
  t_engine = this;
  t_host   = &m_host;
  std::string err;
  bool bOk = init(err);
  {
    std::lock_guard<std::mutex> lock(m_mutexStart);
    m_startError = bOk ? "" : err;
    m_bStarted   = true;
  }
  m_cvStart.notify_all();

  while (bOk) {
    ScriptJob job;
    {
      std::unique_lock<std::mutex> lock(m_mutex);
      m_bBusy = false;
      if (m_queue.empty()) {
        m_cvIdle.notify_all();
      }
      m_cv.wait(lock, [this] { return m_bQuit || !m_queue.empty(); });
      if (m_bQuit) {
        break;
      }
      job = std::move(m_queue.front());
      m_queue.pop_front();
      m_bBusy = true;
    }
    runJob(job);
  }

  for (uint32_t v : m_compiled) {
    jerry_value_free(v);
  }
  for (uint32_t v : m_states) {
    jerry_value_free(v);
  }
  m_compiled.clear();
  m_states.clear();
  if (m_vscp) {
    jerry_value_free(m_vscp);
    m_vscp = 0;
  }
  jerry_cleanup();
  jerry_port_context_free();
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bBusy = false;
    m_queue.clear();
  }
  m_cvIdle.notify_all();
  t_engine = nullptr;
  t_host   = nullptr;
}

} // namespace dm
