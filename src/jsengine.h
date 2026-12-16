// jsengine.h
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

#ifndef VSCPL2DRV_DM_JSENGINE_H
#define VSCPL2DRV_DM_JSENGINE_H

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace dm {

/// A piece of JavaScript: a stored script, or the code of a row
struct ScriptUnit {
  std::string name;
  std::string code;
};

/// One run of a script
struct ScriptJob {
  int unit = 0;
  std::string row;
  std::string argument;
  std::string eventJson; ///< The event, as JSON
};

/// What scripts can do
struct ScriptHost {
  std::function<void(int level, const std::string &text)> log; ///< level: spdlog level
  std::function<bool(const std::string &event, std::string &err)> send;
  std::function<bool(const std::string &row, bool bEnable)> enableRow;
  std::string driverGuid;
};

class ScriptEngine {
public:
  ScriptEngine(void) = default;
  ~ScriptEngine(void);

  /*!
    Compile the scripts and start the thread
    @param units The scripts
    @param host The callbacks
    @param timeoutMs A run is stopped after this long
    @param maxQueue At most this many runs wait
    @param err Set to the reason when it fails
    @return true on success
  */
  bool start(const std::vector<ScriptUnit> &units,
             const ScriptHost &host,
             unsigned timeoutMs,
             size_t maxQueue,
             std::string &err);

  void stop(void);

  /// Queue a run: false if the queue is full
  bool post(ScriptJob &&job);

  bool running(void) const { return m_thread.joinable(); }

  uint64_t runs(void) const { return m_runs; }
  uint64_t failures(void) const { return m_failures; }
  uint64_t dropped(void) const { return m_dropped; }

  /// Wait until all queued runs are done (for the tests)
  void drain(void);

private:
  void worker(void);
  bool init(std::string &err);
  void runJob(const ScriptJob &job);

  std::vector<ScriptUnit> m_units;
  ScriptHost m_host;
  unsigned m_timeoutMs = 100;
  size_t m_maxQueue    = 1000;

  std::thread m_thread;
  std::mutex m_mutex;
  std::condition_variable m_cv;
  std::condition_variable m_cvIdle;
  std::deque<ScriptJob> m_queue;
  bool m_bQuit = false;
  bool m_bBusy = false;

  // Start-up result
  std::mutex m_mutexStart;
  std::condition_variable m_cvStart;
  bool m_bStarted = false;
  std::string m_startError;

  uint64_t m_runs     = 0;
  uint64_t m_failures = 0;
  uint64_t m_dropped  = 0;

  // JerryScript values (jerry_value_t), used only by the thread
  std::vector<uint32_t> m_compiled;
  std::vector<uint32_t> m_states;
  uint32_t m_vscp = 0;
};

} // namespace dm

#endif
