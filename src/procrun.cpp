// procrun.cpp
//
// Runs external programs for the program action.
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
#include <cstring>
#include <cwchar>
#include <map>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
// A shared library on macOS gets the environment this way
#include <crt_externs.h>
#define DM_ENVIRON (*_NSGetEnviron())
#else
extern char **environ;
#define DM_ENVIRON environ
#endif
#endif

#include "procrun.h"

#define LOG_DEBUG 1
#define LOG_INFO  2
#define LOG_WARN  3
#define LOG_ERROR 4

namespace dm {

ProgramRunner::~ProgramRunner(void)
{
  stop();
}

bool
ProgramRunner::start(unsigned threads,
                     double timeoutSeconds,
                     size_t maxQueue,
                     std::function<void(int level, const std::string &text)> log)
{
  stop();
  m_bQuit    = false;
  m_timeout  = timeoutSeconds;
  m_maxQueue = maxQueue ? maxQueue : 1;
  m_log      = std::move(log);
  m_busy     = 0;
  try {
    for (unsigned i = 0; i < (threads ? threads : 1); i++) {
      m_threads.emplace_back(&ProgramRunner::worker, this);
    }
  }
  catch (...) {
    stop();
    return false;
  }
  return true;
}

void
ProgramRunner::stop(void)
{
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bQuit = true;
  }
  m_cv.notify_all();
  for (std::thread &t : m_threads) {
    if (t.joinable()) {
      t.join();
    }
  }
  m_threads.clear();
  std::lock_guard<std::mutex> lock(m_mutex);
  m_queue.clear();
}

bool
ProgramRunner::post(ProgramJob &&job)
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
ProgramRunner::drain(void)
{
  std::unique_lock<std::mutex> lock(m_mutex);
  m_cvIdle.wait_for(lock, std::chrono::seconds(60), [this] { return m_queue.empty() && (0 == m_busy); });
}

void
ProgramRunner::worker(void)
{
  for (;;) {
    ProgramJob job;
    {
      std::unique_lock<std::mutex> lock(m_mutex);
      m_cv.wait(lock, [this] { return m_bQuit || !m_queue.empty(); });
      if (m_bQuit) {
        return;
      }
      job = std::move(m_queue.front());
      m_queue.pop_front();
      m_busy++;
    }
    run(job);
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      m_busy--;
      if (m_queue.empty() && (0 == m_busy)) {
        m_cvIdle.notify_all();
      }
    }
  }
}

#ifdef _WIN32

static std::wstring
wide(const std::string &s)
{
  if (s.empty()) {
    return std::wstring();
  }
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

// One argument, quoted the way the C runtime reads it
static std::wstring
quoteArg(const std::wstring &a)
{
  if (!a.empty() && (std::wstring::npos == a.find_first_of(L" \t\n\v\""))) {
    return a;
  }
  std::wstring out = L"\"";
  for (size_t i = 0;; i++) {
    size_t backslashes = 0;
    while ((i < a.size()) && (L'\\' == a[i])) {
      i++;
      backslashes++;
    }
    if (i == a.size()) {
      out.append(backslashes * 2, L'\\');
      break;
    }
    if (L'"' == a[i]) {
      out.append(backslashes * 2 + 1, L'\\');
      out.push_back(L'"');
    }
    else {
      out.append(backslashes, L'\\');
      out.push_back(a[i]);
    }
  }
  out.push_back(L'"');
  return out;
}

struct ciLess {
  bool operator()(const std::wstring &a, const std::wstring &b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; }
};

void
ProgramRunner::run(const ProgramJob &job)
{
  std::wstring cmd;
  for (const std::string &a : job.argv) {
    if (!cmd.empty()) {
      cmd += L' ';
    }
    cmd += quoteArg(wide(a));
  }

  // The environment, with the event added
  std::map<std::wstring, std::wstring, ciLess> env;
  wchar_t *block = GetEnvironmentStringsW();
  if (block) {
    for (wchar_t *p = block; *p; p += wcslen(p) + 1) {
      std::wstring e(p);
      size_t eq = e.find(L'=', 1);
      if (std::wstring::npos != eq) {
        env[e.substr(0, eq)] = e.substr(eq + 1);
      }
    }
    FreeEnvironmentStringsW(block);
  }
  for (const auto &kv : job.env) {
    env[wide(kv.first)] = wide(kv.second);
  }
  std::wstring envBlock;
  for (const auto &kv : env) {
    envBlock += kv.first + L"=" + kv.second;
    envBlock.push_back(L'\0');
  }
  envBlock.push_back(L'\0');

  STARTUPINFOW si;
  PROCESS_INFORMATION pi;
  memset(&si, 0, sizeof(si));
  memset(&pi, 0, sizeof(pi));
  si.cb = sizeof(si);
  std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back(L'\0');
  if (!CreateProcessW(nullptr,
                      cmdBuf.data(),
                      nullptr,
                      nullptr,
                      FALSE,
                      CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW,
                      &envBlock[0],
                      nullptr,
                      &si,
                      &pi)) {
    m_failures++;
    if (m_log) {
      m_log(LOG_ERROR,
            "row '" + job.row + "': can not start '" + job.argv[0] + "' (error " + std::to_string(GetLastError()) + ")");
    }
    return;
  }
  m_started++;
  CloseHandle(pi.hThread);

  auto start = std::chrono::steady_clock::now();
  for (;;) {
    if (WAIT_OBJECT_0 == WaitForSingleObject(pi.hProcess, 20)) {
      break;
    }
    bool bQuit;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      bQuit = m_bQuit;
    }
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (bQuit || ((m_timeout > 0) && (t > m_timeout))) {
      TerminateProcess(pi.hProcess, 1);
      WaitForSingleObject(pi.hProcess, 5000);
      m_failures++;
      if (m_log && !bQuit) {
        m_log(LOG_WARN, "row '" + job.row + "': '" + job.argv[0] + "' ran too long and was stopped");
      }
      CloseHandle(pi.hProcess);
      return;
    }
  }
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  if (0 != code) {
    m_failures++;
    if (m_log) {
      m_log(LOG_WARN, "row '" + job.row + "': '" + job.argv[0] + "' ended with " + std::to_string(code));
    }
  }
  else if (m_log) {
    m_log(LOG_DEBUG, "row '" + job.row + "': '" + job.argv[0] + "' done");
  }
}

#else

void
ProgramRunner::run(const ProgramJob &job)
{
  // The environment, with the event added
  std::vector<std::string> env;
  for (char **e = DM_ENVIRON; e && *e; e++) {
    std::string s(*e);
    bool bReplaced = false;
    for (const auto &kv : job.env) {
      if ((s.size() > kv.first.size()) && (0 == s.compare(0, kv.first.size(), kv.first)) && ('=' == s[kv.first.size()])) {
        bReplaced = true;
        break;
      }
    }
    if (!bReplaced) {
      env.push_back(s);
    }
  }
  for (const auto &kv : job.env) {
    env.push_back(kv.first + "=" + kv.second);
  }
  std::vector<char *> envp;
  for (std::string &s : env) {
    envp.push_back(&s[0]);
  }
  envp.push_back(nullptr);

  std::vector<std::string> args = job.argv;
  std::vector<char *> argv;
  for (std::string &a : args) {
    argv.push_back(&a[0]);
  }
  argv.push_back(nullptr);

  // Output goes nowhere: the driver has no console
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);

  // The program gets a process group of its own, so it and its children
  // can be stopped together
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&attr, 0);

  pid_t pid = 0;
  int rv    = posix_spawnp(&pid, argv[0], &fa, &attr, argv.data(), envp.data());
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&attr);
  if (0 != rv) {
    m_failures++;
    if (m_log) {
      m_log(LOG_ERROR, "row '" + job.row + "': can not start '" + job.argv[0] + "': " + strerror(rv));
    }
    return;
  }
  m_started++;

  auto start   = std::chrono::steady_clock::now();
  int status   = 0;
  unsigned nap = 1;
  for (;;) {
    pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == pid) {
      break;
    }
    if (r < 0) {
      status = 0;
      break;
    }
    bool bQuit;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      bQuit = m_bQuit;
    }
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (bQuit || ((m_timeout > 0) && (t > m_timeout))) {
      kill(-pid, SIGKILL);
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      m_failures++;
      if (m_log && !bQuit) {
        m_log(LOG_WARN, "row '" + job.row + "': '" + job.argv[0] + "' ran too long and was stopped");
      }
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(nap));
    if (nap < 20) {
      nap *= 2;
    }
  }

  // posix_spawnp reports a missing program as exit code 127 on some systems
  if (WIFEXITED(status) && (0 == WEXITSTATUS(status))) {
    if (m_log) {
      m_log(LOG_DEBUG, "row '" + job.row + "': '" + job.argv[0] + "' done");
    }
    return;
  }
  m_failures++;
  if (m_log) {
    if (WIFEXITED(status)) {
      m_log(LOG_WARN,
            "row '" + job.row + "': '" + job.argv[0] + "' ended with " + std::to_string(WEXITSTATUS(status)) +
              ((127 == WEXITSTATUS(status)) ? " (not found?)" : ""));
    }
    else {
      m_log(LOG_WARN, "row '" + job.row + "': '" + job.argv[0] + "' was stopped by a signal");
    }
  }
}

#endif

} // namespace dm
