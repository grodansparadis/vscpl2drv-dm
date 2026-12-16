// dmcore.h
//
// The decision matrix: rows that match events, and the text forms of an event
// (the VSCP event string, JSON and argument templates).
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

#ifndef VSCPL2DRV_DM_DMCORE_H
#define VSCPL2DRV_DM_DMCORE_H

#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <vscp.h>

#include "measurement.h"

namespace dm {

/// A comparison
enum class CmpOp : uint8_t { EQ, NE, LT, LE, GT, GE, ANY_BITS };

/// A condition on one data byte: (data[index] & mask) op value
struct ByteCond {
  uint16_t index = 0;
  uint8_t mask   = 0xFF;
  uint8_t value  = 0;
  CmpOp op       = CmpOp::EQ;
};

/// What a row does
enum class ActionType : uint8_t { SEND_EVENT, LOG, PROGRAM, LIBRARY, SCRIPT };

/// A text with {{...}} fields that are filled in from the event
class Template {
public:
  /*!
    Compile a template
    @param text The text
    @param err Set to the reason when it fails
    @return true if all fields are known
  */
  bool compile(const std::string &text, std::string &err);

  /// True if the text has no fields
  bool isConstant(void) const { return m_bConstant; }

  /// The text as given
  const std::string &text(void) const { return m_text; }

  /// One part: a literal text (field < 0) or a field
  struct Part {
    std::string literal;
    int field = -1;
    int param = 0; ///< data[n]: n
  };

  const std::vector<Part> &parts(void) const { return m_parts; }

private:
  std::string m_text;
  std::vector<Part> m_parts;
  bool m_bConstant = true;
};

/// The time of day a row is active
struct TimeWindow {
  bool bEnable      = false;
  int from          = 0;    ///< Minutes after midnight
  int to            = 1440; ///< Minutes after midnight (to < from: over midnight)
  uint8_t weekdays  = 0x7F; ///< Bit 0 Monday ... bit 6 Sunday
  int64_t dateFrom  = 0;    ///< YYYYMMDD, 0: any
  int64_t dateTo    = 0;    ///< YYYYMMDD, 0: any
};

/// One row of the decision matrix
struct Row {
  std::string name;
  bool bEnable = true;

  // What the row matches. An empty list matches all.
  std::vector<std::pair<uint16_t, uint16_t>> classes;
  std::vector<std::pair<uint16_t, uint16_t>> types;
  uint8_t priorityMin = 0;
  uint8_t priorityMax = 7;
  uint16_t headMask   = 0;
  uint16_t headValue  = 0;
  bool bGuid          = false;
  uint64_t guid[2]    = { 0, 0 };
  uint64_t guidMask[2] = { 0, 0 };
  bool bObid       = false;
  uint32_t obid    = 0;
  uint16_t sizeMin = 0;
  uint16_t sizeMax = 0xFFFF;
  std::vector<ByteCond> data;

  // Measurements
  bool bMeasurement = false;
  int sensorIndex   = -1;
  int unit          = -1;
  int index         = -1;
  int zone          = -1;
  int subzone       = -1;
  bool bValue       = false;
  CmpOp valueOp     = CmpOp::GT;
  double value      = 0;
  bool bEdge        = false; ///< Fire when the condition becomes true
  double hysteresis = 0;
  bool bArmed       = true;

  TimeWindow time;
  double minInterval = 0;
  bool bStop         = false; ///< No more rows are checked when this row fires

  // The action
  ActionType action = ActionType::LOG;
  std::string argument;
  Template tmpl;          ///< The argument (send-event, log), or the text after ';' (library, script)
  std::vector<Template> argv; ///< program: the command split in arguments
  std::string target;     ///< library: the path; script: the script name
  std::string function;   ///< library: the function
  int scriptId = -1;      ///< script: the stored script (-1: the argument is the code)
  bool bForward = false;  ///< send-event "{{event}}": the event is sent on as it is

  // State, used by the matching thread
  double lastFired  = -1e300;
  uint64_t matches  = 0;
  uint64_t fired    = 0;
  uint64_t errors   = 0;
};

/// What the matching knows about the event being checked
struct EventContext {
  const vscpEvent *pev = nullptr;
  double now           = 0; ///< Seconds since 1970 (UTC)

  // Decoded when a row needs it
  bool bMeasDone = false;
  bool bMeasOk   = false;
  measurement meas{};
  bool bTimeDone = false;
  int minuteOfDay = 0;
  int weekday     = 0; ///< 0 Monday
  int64_t date    = 0; ///< YYYYMMDD

  // Text forms, made when an action needs them
  bool bStringDone = false;
  std::string str;
  bool bJsonDone = false;
  std::string jsonText;

  const measurement *measurementOf(void);
  void localTime(void);
  const std::string &eventString(void);
  const std::string &eventJson(void);
};

/// The rows
class Matrix {
public:
  /*!
    Read the rows from the configuration
    @param rows The "rows" array
    @param scriptNames The names of the stored scripts (a script action names one)
    @param err Set to the reason when it fails
    @return true on success
  */
  bool load(const nlohmann::json &rows, const std::vector<std::string> &scriptNames, std::string &err);

  /*!
    Check an event against the rows
    @param ctx The event
    @param fire Called for each row that fires, in row order
    @return The number of rows that fired
  */
  size_t match(EventContext &ctx, const std::function<void(Row &, EventContext &)> &fire);

  std::vector<Row> &rows(void) { return m_rows; }

  /// The row with this name, or nullptr
  Row *find(const std::string &name);

private:
  const std::vector<uint32_t> &candidates(uint16_t vscpClass, uint16_t vscpType);
  bool matchRest(Row &r, EventContext &ctx);

  std::vector<Row> m_rows;
  std::unordered_map<uint32_t, std::vector<uint32_t>> m_cache;
};

/*!
  Fill in a template
  @param t The template
  @param ctx The event
  @param row The row's name
  @param driverGuid The driver's GUID
  @return The text
*/
std::string
expand(const Template &t, EventContext &ctx, const std::string &row, const uint8_t *driverGuid);

/*!
  The event as a VSCP event string: head,class,type,obid,datetime,timestamp,GUID,data...
*/
std::string
eventToString(const vscpEvent *pev);

/*!
  The event as JSON
*/
nlohmann::json
eventToJson(const vscpEvent *pev);

/*!
  Read an event from a VSCP event string or a JSON object. Empty or "-" GUID:
  the driver's GUID. Empty date: now.
  @param text The text
  @param driverGuid The driver's GUID
  @param ev Set to the event: ev.pdata is allocated with new[] (or nullptr)
  @param err Set to the reason when it fails
  @param pbDated Set to true if the text gives the date
  @return true on success
*/
bool
parseEvent(const std::string &text, const uint8_t *driverGuid, vscpEvent &ev, std::string &err, bool *pbDated = nullptr);

/// The event's date and time, "2026-12-16T10:20:30Z" (or "" if not set)
std::string
eventDateTime(const vscpEvent *pev);

/// A GUID as text, FF:FF:...
std::string
guidToString(const uint8_t *guid);

/// Read a GUID: 16 hex bytes separated by ':' ("-" or "" gives false)
bool
parseGuid(const std::string &text, uint8_t *guid);

/*!
  A time in seconds: a number, or a text like "90s", "15m", "1h30m", "1d", "250ms"
*/
bool
parseSeconds(const nlohmann::json &j, double &seconds);

/// Set the event's date and time fields to now (UTC) and its timestamp
void
stampNow(vscpEvent &ev);

/// Split a command line in arguments, with "..." and '...' quoting
bool
splitCommand(const std::string &cmd, std::vector<std::string> &args, std::string &err);

} // namespace dm

#endif
