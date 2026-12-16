// dm.h
//
// The decision matrix driver.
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

#ifndef VSCPL2DRV_DM_DM_H
#define VSCPL2DRV_DM_DM_H

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <vscp.h>

#include "dmcore.h"
#include "jsengine.h"
#include "procrun.h"

#define DM_MAX_QUEUE    100000
#define HLO_MAX_PAYLOAD 495

/// Everything a configuration gives: built before it replaces the running one
struct dmSetup {
  dm::Matrix matrix;
  std::vector<dm::ScriptUnit> units;
  std::vector<void *> rowFunctions;          ///< library: the function of each row
  std::map<std::string, void *> libraries;   ///< path -> handle
  /// send-event with a fixed event: made once
  struct constEvent {
    bool bUsed  = false;
    bool bDated = false; ///< The argument gives the date: it is not set to now
    vscpEvent ev{};
    std::vector<uint8_t> data;
  };
  std::vector<constEvent> rowEvents;
};

class CDmDrv {

public:
  CDmDrv(void);
  ~CDmDrv(void);

  /*!
    Read the configuration and start
    @param config Path to the JSON configuration, or the JSON itself
    @param pguid The driver's GUID (16 bytes)
    @return VSCP_ERROR_SUCCESS or an error code
  */
  int open(const std::string &config, const uint8_t *pguid);

  void close(void);

  /// An event from the host (VSCPWrite)
  void eventFromHost(const vscpEvent *pEvent);

  /// An event to the host (VSCPRead): CANAL_ERROR_SUCCESS or CANAL_ERROR_TIMEOUT
  int readEvent(vscpEvent *pEvent, unsigned long timeout);

  // For library actions (any thread)
  bool sendText(const std::string &text, std::string &err);
  bool requestEnable(const std::string &row, bool bEnable);
  void logText(int level, const std::string &text);

private:
  int loadConfig(const std::string &config, nlohmann::json &j);
  int readSettings(const nlohmann::json &j);
  bool buildSetup(const nlohmann::json &j, dmSetup &setup, std::string &err);
  void freeSetup(dmSetup &setup);
  bool startEngines(std::string &err);
  void stopEngines(void);
  void setupLogger(void);
  void worker(void);
  void handleHostEvent(const vscpEvent *pEvent);
  void fire(dm::Row &r, dm::EventContext &ctx);
  void applyControl(void);
  void handleHlo(const vscpEvent *pEvent);
  nlohmann::json hloCommand(const nlohmann::json &cmd);
  bool reload(std::string &err);
  void addToReceiveQueue(vscpEvent *pEvent);
  void countError(dm::Row &r, const std::string &text);

  std::string m_configSource; ///< Path or JSON, for reload
  bool m_bDebug;
  size_t m_maxQueueSize;
  bool m_bHlo;
  bool m_bMatchOwn;
  unsigned m_scriptTimeoutMs;
  size_t m_scriptQueue;
  unsigned m_programThreads;
  double m_programTimeout;
  size_t m_programQueue;
  uint8_t m_guid[16];
  std::string m_guidText;

  // Logging
  bool m_bConsoleLogEnable;
  int m_consoleLogLevel;
  std::string m_consoleLogPattern;
  bool m_bFileLogEnable;
  int m_fileLogLevel;
  std::string m_fileLogPattern;
  std::string m_fileLogPath;
  size_t m_fileLogMaxSize;
  size_t m_fileLogMaxFiles;

  // The rows: used by the worker thread only
  std::unique_ptr<dmSetup> m_setup;

  dm::ScriptEngine m_scripts;
  dm::ProgramRunner m_programs;

  // Worker
  std::thread m_thread;
  std::mutex m_mutexHost;
  std::condition_variable m_cvHost;
  std::deque<vscpEvent *> m_hostQueue;
  bool m_bQuit;
  uint64_t m_dropped;

  // Enable/disable from scripts and libraries
  std::mutex m_mutexControl;
  std::vector<std::pair<std::string, bool>> m_control;
  std::set<std::string> m_rowNames;
  std::atomic<bool> m_bControl;

  // Statistics (worker thread)
  uint64_t m_events;
  uint64_t m_fired;
  double m_matchSeconds;
  double m_maxMatchSeconds;
  double m_started;

  // Events to the host
  std::mutex m_mutexReceive;
  std::condition_variable m_cvReceive;
  std::deque<vscpEvent *> m_receiveQueue;
  std::atomic<uint64_t> m_sent;
};

#endif
