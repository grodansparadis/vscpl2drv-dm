// procrun.h
//
// Runs external programs for the program action, in a few threads of their
// own, so the matching never waits for a program.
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

#ifndef VSCPL2DRV_DM_PROCRUN_H
#define VSCPL2DRV_DM_PROCRUN_H

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace dm {

/// One program to run
struct ProgramJob {
  std::string row;
  std::vector<std::string> argv;
  std::vector<std::pair<std::string, std::string>> env; ///< Added to the environment
};

class ProgramRunner {
public:
  ProgramRunner(void) = default;
  ~ProgramRunner(void);

  /*!
    Start the threads
    @param threads How many programs can run at once
    @param timeoutSeconds A program is stopped after this long (0: never)
    @param maxQueue At most this many programs wait
    @param log Called with a spdlog level and a text
  */
  bool start(unsigned threads,
             double timeoutSeconds,
             size_t maxQueue,
             std::function<void(int level, const std::string &text)> log);

  void stop(void);

  /// Queue a program: false if the queue is full
  bool post(ProgramJob &&job);

  uint64_t started(void) const { return m_started; }
  uint64_t failures(void) const { return m_failures; }
  uint64_t dropped(void) const { return m_dropped; }

  /// Wait until all queued programs are done (for the tests)
  void drain(void);

private:
  void worker(void);
  void run(const ProgramJob &job);

  std::vector<std::thread> m_threads;
  std::mutex m_mutex;
  std::condition_variable m_cv;
  std::condition_variable m_cvIdle;
  std::deque<ProgramJob> m_queue;
  bool m_bQuit      = false;
  unsigned m_busy   = 0;
  double m_timeout  = 60;
  size_t m_maxQueue = 1000;
  std::function<void(int, const std::string &)> m_log;

  std::atomic<uint64_t> m_started{ 0 };
  std::atomic<uint64_t> m_failures{ 0 };
  std::atomic<uint64_t> m_dropped{ 0 };
};

} // namespace dm

#endif
