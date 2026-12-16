// dmcore.cpp
//
// The decision matrix: rows that match events, and the text forms of an event.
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
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dmcore.h"

using json = nlohmann::json;

namespace dm {

// The template fields
enum Field {
  F_CLASS,
  F_TYPE,
  F_HEAD,
  F_PRIORITY,
  F_OBID,
  F_TIMESTAMP,
  F_SIZEDATA,
  F_GUID,
  F_NICKNAME,
  F_DATA,
  F_DATAHEX,
  F_DATAN,
  F_DATETIME,
  F_VALUE,
  F_UNIT,
  F_SENSORINDEX,
  F_INDEX,
  F_ZONE,
  F_SUBZONE,
  F_MEASTYPE,
  F_EVENT,
  F_JSON,
  F_ROW,
  F_DRIVERGUID,
  F_NOW,
  F_UNIXTIME
};

static const struct {
  const char *name;
  Field field;
} s_fields[] = { { "class", F_CLASS },
                 { "type", F_TYPE },
                 { "head", F_HEAD },
                 { "priority", F_PRIORITY },
                 { "obid", F_OBID },
                 { "timestamp", F_TIMESTAMP },
                 { "sizedata", F_SIZEDATA },
                 { "guid", F_GUID },
                 { "nickname", F_NICKNAME },
                 { "data", F_DATA },
                 { "data-hex", F_DATAHEX },
                 { "datetime", F_DATETIME },
                 { "value", F_VALUE },
                 { "unit", F_UNIT },
                 { "sensor-index", F_SENSORINDEX },
                 { "index", F_INDEX },
                 { "zone", F_ZONE },
                 { "subzone", F_SUBZONE },
                 { "measurement-type", F_MEASTYPE },
                 { "event", F_EVENT },
                 { "json", F_JSON },
                 { "row", F_ROW },
                 { "driver-guid", F_DRIVERGUID },
                 { "now", F_NOW },
                 { "unixtime", F_UNIXTIME } };

static std::string
trim(const std::string &s)
{
  size_t a = s.find_first_not_of(" \t\r\n");
  if (std::string::npos == a) {
    return "";
  }
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

static std::string
lower(std::string s)
{
  for (char &c : s) {
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

// A whole number from a number or a text ("0x20", "32", "0b101")
static bool
readInt(const json &j, int64_t min, int64_t max, int64_t &value)
{
  if (j.is_number_integer()) {
    value = j.get<int64_t>();
  }
  else if (j.is_number_float()) {
    double d = j.get<double>();
    if (d != std::floor(d)) {
      return false;
    }
    value = static_cast<int64_t>(d);
  }
  else if (j.is_string()) {
    std::string s = trim(j.get<std::string>());
    if (s.empty()) {
      return false;
    }
    char *end = nullptr;
    int base  = 10;
    const char *p = s.c_str();
    if ((s.size() > 2) && ('0' == s[0]) && (('x' == s[1]) || ('X' == s[1]))) {
      base = 16;
      p += 2;
    }
    else if ((s.size() > 2) && ('0' == s[0]) && (('b' == s[1]) || ('B' == s[1]))) {
      base = 2;
      p += 2;
    }
    long long v = strtoll(p, &end, base);
    if ((nullptr == end) || ('\0' != *end) || (end == p)) {
      return false;
    }
    value = v;
  }
  else {
    return false;
  }
  return (value >= min) && (value <= max);
}

// A list of numbers and ranges: 10, "10", "60-64", [10, "60-64"], "*"
static bool
readRanges(const json &j, int64_t max, std::vector<std::pair<uint16_t, uint16_t>> &ranges)
{
  ranges.clear();
  std::vector<json> items;
  if (j.is_array()) {
    for (const json &e : j) {
      items.push_back(e);
    }
  }
  else {
    items.push_back(j);
  }
  for (const json &e : items) {
    if (e.is_string()) {
      std::string s = trim(e.get<std::string>());
      if ("*" == s) {
        ranges.clear();
        return true;
      }
      size_t dash = s.find('-', 1);
      if (std::string::npos != dash) {
        int64_t a, b;
        if (!readInt(json(trim(s.substr(0, dash))), 0, max, a) || !readInt(json(trim(s.substr(dash + 1))), 0, max, b) ||
            (b < a)) {
          return false;
        }
        ranges.push_back({ static_cast<uint16_t>(a), static_cast<uint16_t>(b) });
        continue;
      }
    }
    int64_t v;
    if (!readInt(e, 0, max, v)) {
      return false;
    }
    ranges.push_back({ static_cast<uint16_t>(v), static_cast<uint16_t>(v) });
  }
  return true;
}

static bool
inRanges(const std::vector<std::pair<uint16_t, uint16_t>> &ranges, uint16_t v)
{
  if (ranges.empty()) {
    return true;
  }
  for (const auto &r : ranges) {
    if ((v >= r.first) && (v <= r.second)) {
      return true;
    }
  }
  return false;
}

static bool
readOp(const json &j, CmpOp &op)
{
  if (!j.is_string()) {
    return false;
  }
  std::string s = trim(j.get<std::string>());
  if (("==" == s) || ("=" == s) || ("eq" == s)) {
    op = CmpOp::EQ;
  }
  else if (("!=" == s) || ("ne" == s)) {
    op = CmpOp::NE;
  }
  else if (("<" == s) || ("lt" == s)) {
    op = CmpOp::LT;
  }
  else if (("<=" == s) || ("le" == s)) {
    op = CmpOp::LE;
  }
  else if ((">" == s) || ("gt" == s)) {
    op = CmpOp::GT;
  }
  else if ((">=" == s) || ("ge" == s)) {
    op = CmpOp::GE;
  }
  else if (("&" == s) || ("any-bits" == s)) {
    op = CmpOp::ANY_BITS;
  }
  else {
    return false;
  }
  return true;
}

template<typename T>
static bool
compare(CmpOp op, T a, T b)
{
  switch (op) {
    case CmpOp::EQ:
      return a == b;
    case CmpOp::NE:
      return a != b;
    case CmpOp::LT:
      return a < b;
    case CmpOp::LE:
      return a <= b;
    case CmpOp::GT:
      return a > b;
    case CmpOp::GE:
      return a >= b;
    case CmpOp::ANY_BITS:
      return false;
  }
  return false;
}

static uint64_t
load64(const uint8_t *p)
{
  uint64_t v;
  memcpy(&v, p, 8);
  return v;
}

///////////////////////////////////////////////////////////////////////////////
// Texts
//

std::string
guidToString(const uint8_t *guid)
{
  char buf[48];
  snprintf(buf,
           sizeof(buf),
           "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X",
           guid[0],
           guid[1],
           guid[2],
           guid[3],
           guid[4],
           guid[5],
           guid[6],
           guid[7],
           guid[8],
           guid[9],
           guid[10],
           guid[11],
           guid[12],
           guid[13],
           guid[14],
           guid[15]);
  return buf;
}

bool
parseGuid(const std::string &text, uint8_t *guid)
{
  std::string s = trim(text);
  if (s.empty() || ("-" == s)) {
    return false;
  }
  size_t pos = 0;
  for (int i = 0; i < 16; i++) {
    size_t end = s.find(':', pos);
    std::string part = trim(s.substr(pos, (std::string::npos == end) ? std::string::npos : end - pos));
    if (part.empty() || (part.size() > 2) || !isxdigit(static_cast<unsigned char>(part[0])) ||
        ((2 == part.size()) && !isxdigit(static_cast<unsigned char>(part[1])))) {
      return false;
    }
    guid[i] = static_cast<uint8_t>(strtoul(part.c_str(), nullptr, 16));
    if (15 == i) {
      return std::string::npos == end;
    }
    if (std::string::npos == end) {
      return false;
    }
    pos = end + 1;
  }
  return false;
}

bool
parseSeconds(const json &j, double &seconds)
{
  if (j.is_number()) {
    seconds = j.get<double>();
    return seconds >= 0;
  }
  if (!j.is_string()) {
    return false;
  }
  std::string s = lower(trim(j.get<std::string>()));
  if (s.empty()) {
    return false;
  }
  double total = 0;
  size_t pos   = 0;
  bool bAny    = false;
  while (pos < s.size()) {
    size_t start = pos;
    while ((pos < s.size()) && (isdigit(static_cast<unsigned char>(s[pos])) || ('.' == s[pos]))) {
      pos++;
    }
    if (pos == start) {
      return false;
    }
    double n = atof(s.substr(start, pos - start).c_str());
    std::string unit;
    while ((pos < s.size()) && isalpha(static_cast<unsigned char>(s[pos]))) {
      unit += s[pos++];
    }
    if (unit.empty()) {
      // A plain number, only on its own
      if (bAny || (pos != s.size())) {
        return false;
      }
      total = n;
    }
    else if ("ms" == unit) {
      total += n / 1000;
    }
    else if ("s" == unit) {
      total += n;
    }
    else if ("m" == unit) {
      total += n * 60;
    }
    else if ("h" == unit) {
      total += n * 3600;
    }
    else if ("d" == unit) {
      total += n * 86400;
    }
    else if ("w" == unit) {
      total += n * 604800;
    }
    else {
      return false;
    }
    bAny = true;
  }
  seconds = total;
  return true;
}

static bool
isNsFrame(const vscpEvent *pev)
{
  return (pev->head & VSCP_HEADER16_FRAME_VERSION_MASK) == VSCP_HEADER16_FRAME_VERSION_UNIX_NS;
}

std::string
eventDateTime(const vscpEvent *pev)
{
  char buf[40];
  if (isNsFrame(pev)) {
    time_t secs = static_cast<time_t>(pev->timestamp_ns / 1000000000ULL);
    struct tm tmv;
#ifdef _WIN32
    gmtime_s(&tmv, &secs);
#else
    gmtime_r(&secs, &tmv);
#endif
    snprintf(buf,
             sizeof(buf),
             "%04d-%02d-%02dT%02d:%02d:%02dZ",
             tmv.tm_year + 1900,
             tmv.tm_mon + 1,
             tmv.tm_mday,
             tmv.tm_hour,
             tmv.tm_min,
             tmv.tm_sec);
    return buf;
  }
  if (!(pev->year || pev->month || pev->day || pev->hour || pev->minute || pev->second)) {
    return "";
  }
  snprintf(buf,
           sizeof(buf),
           "%04d-%02d-%02dT%02d:%02d:%02dZ",
           pev->year,
           pev->month,
           pev->day,
           pev->hour,
           pev->minute,
           pev->second);
  return buf;
}

static uint32_t
eventTimestamp(const vscpEvent *pev)
{
  if (isNsFrame(pev)) {
    return static_cast<uint32_t>(pev->timestamp_ns / 1000);
  }
  return pev->timestamp;
}

std::string
eventToString(const vscpEvent *pev)
{
  std::string s;
  s.reserve(64 + pev->sizeData * 5);
  s += std::to_string(pev->head);
  s += ',';
  s += std::to_string(pev->vscp_class);
  s += ',';
  s += std::to_string(pev->vscp_type);
  s += ',';
  s += std::to_string(pev->obid);
  s += ',';
  s += eventDateTime(pev);
  s += ',';
  s += std::to_string(eventTimestamp(pev));
  s += ',';
  s += guidToString(pev->GUID);
  char buf[8];
  for (uint16_t i = 0; (i < pev->sizeData) && pev->pdata; i++) {
    snprintf(buf, sizeof(buf), ",0x%02X", pev->pdata[i]);
    s += buf;
  }
  return s;
}

json
eventToJson(const vscpEvent *pev)
{
  json j;
  j["head"]      = pev->head;
  j["priority"]  = (pev->head & VSCP_HEADER_PRIORITY_MASK) >> 5;
  j["obid"]      = pev->obid;
  j["datetime"]  = eventDateTime(pev);
  j["timestamp"] = eventTimestamp(pev);
  j["class"]     = pev->vscp_class;
  j["type"]      = pev->vscp_type;
  j["guid"]      = guidToString(pev->GUID);
  json data      = json::array();
  for (uint16_t i = 0; (i < pev->sizeData) && pev->pdata; i++) {
    data.push_back(pev->pdata[i]);
  }
  j["data"] = data;
  measurement m;
  if (decodeMeasurement(pev->vscp_class, pev->vscp_type, pev->pdata, pev->pdata ? pev->sizeData : 0, m)) {
    json jm;
    jm["value"]        = m.value;
    jm["unit"]         = m.unit;
    jm["sensor-index"] = m.sensorIndex;
    jm["type"]         = m.measType;
    if (m.bZone) {
      jm["index"]   = m.index;
      jm["zone"]    = m.zone;
      jm["subzone"] = m.subzone;
    }
    j["measurement"] = jm;
  }
  return j;
}

void
stampNow(vscpEvent &ev)
{
  time_t tt = time(nullptr);
  struct tm tmv;
#ifdef _WIN32
  gmtime_s(&tmv, &tt);
#else
  gmtime_r(&tt, &tmv);
#endif
  ev.head &= static_cast<uint16_t>(~VSCP_HEADER16_FRAME_VERSION_MASK);
  ev.year      = static_cast<uint16_t>(tmv.tm_year + 1900);
  ev.month     = static_cast<uint8_t>(tmv.tm_mon + 1);
  ev.day       = static_cast<uint8_t>(tmv.tm_mday);
  ev.hour      = static_cast<uint8_t>(tmv.tm_hour);
  ev.minute    = static_cast<uint8_t>(tmv.tm_min);
  ev.second    = static_cast<uint8_t>(tmv.tm_sec);
  ev.timestamp = static_cast<uint32_t>(
    std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// "2026-12-16T10:20:30Z" (or with a space, without Z)
static bool
parseDateTime(const std::string &text, vscpEvent &ev)
{
  int y, mo, d, h, mi, s;
  if (6 != sscanf(text.c_str(), "%d-%d-%d%*1[T ]%d:%d:%d", &y, &mo, &d, &h, &mi, &s)) {
    return false;
  }
  if ((y < 1970) || (y > 9999) || (mo < 1) || (mo > 12) || (d < 1) || (d > 31) || (h > 23) || (mi > 59) || (s > 60) ||
      (h < 0) || (mi < 0) || (s < 0)) {
    return false;
  }
  ev.year   = static_cast<uint16_t>(y);
  ev.month  = static_cast<uint8_t>(mo);
  ev.day    = static_cast<uint8_t>(d);
  ev.hour   = static_cast<uint8_t>(h);
  ev.minute = static_cast<uint8_t>(mi);
  ev.second = static_cast<uint8_t>(s);
  return true;
}

static bool
parseEventJson(const json &j, const uint8_t *driverGuid, vscpEvent &ev, std::vector<uint8_t> &data, std::string &err)
{
  int64_t v;
  if (!j.contains("class") || !readInt(j["class"], 0, 0xFFFF, v)) {
    err = "the event needs a class (0-65535)";
    return false;
  }
  ev.vscp_class = static_cast<uint16_t>(v);
  if (!j.contains("type") || !readInt(j["type"], 0, 0xFFFF, v)) {
    err = "the event needs a type (0-65535)";
    return false;
  }
  ev.vscp_type = static_cast<uint16_t>(v);
  if (j.contains("head")) {
    if (!readInt(j["head"], 0, 0xFFFF, v)) {
      err = "'head' must be 0-65535";
      return false;
    }
    ev.head = static_cast<uint16_t>(v);
  }
  if (j.contains("priority")) {
    if (!readInt(j["priority"], 0, 7, v)) {
      err = "'priority' must be 0-7";
      return false;
    }
    ev.head = static_cast<uint16_t>((ev.head & ~VSCP_HEADER_PRIORITY_MASK) | (v << 5));
  }
  if (j.contains("obid")) {
    if (!readInt(j["obid"], 0, 0xFFFFFFFF, v)) {
      err = "'obid' must be 0-4294967295";
      return false;
    }
    ev.obid = static_cast<uint32_t>(v);
  }
  memcpy(ev.GUID, driverGuid, 16);
  if (j.contains("guid") && j["guid"].is_string()) {
    std::string g = trim(j["guid"].get<std::string>());
    if (!g.empty() && ("-" != g) && !parseGuid(g, ev.GUID)) {
      err = "bad GUID '" + g + "'";
      return false;
    }
  }
  if (j.contains("data")) {
    const json &jd = j["data"];
    json items     = json::array();
    if (jd.is_array()) {
      items = jd;
    }
    else if (jd.is_string()) {
      std::string s = jd.get<std::string>();
      size_t pos    = 0;
      while (pos <= s.size()) {
        size_t end        = s.find(',', pos);
        std::string piece = trim(s.substr(pos, (std::string::npos == end) ? std::string::npos : end - pos));
        if (!piece.empty()) {
          items.push_back(piece);
        }
        if (std::string::npos == end) {
          break;
        }
        pos = end + 1;
      }
    }
    else {
      err = "'data' must be an array of bytes or a text like \"1,2,0x03\"";
      return false;
    }
    for (const json &e : items) {
      if (!readInt(e, 0, 255, v)) {
        err = "a data byte must be 0-255";
        return false;
      }
      data.push_back(static_cast<uint8_t>(v));
    }
  }
  return true;
}

bool
parseEvent(const std::string &text, const uint8_t *driverGuid, vscpEvent &ev, std::string &err, bool *pbDated)
{
  memset(&ev, 0, sizeof(ev));
  std::vector<uint8_t> data;
  std::string s = trim(text);
  bool bDate    = false;

  if (!s.empty() && ('{' == s[0])) {
    json j;
    try {
      j = json::parse(s);
    }
    catch (const std::exception &ex) {
      err = std::string("bad JSON: ") + ex.what();
      return false;
    }
    if (!parseEventJson(j, driverGuid, ev, data, err)) {
      return false;
    }
    if (j.contains("datetime") && j["datetime"].is_string() && !trim(j["datetime"].get<std::string>()).empty()) {
      if (!parseDateTime(j["datetime"].get<std::string>(), ev)) {
        err = "bad datetime";
        return false;
      }
      bDate = true;
    }
  }
  else {
    // head,class,type,obid,datetime,timestamp,GUID,data...
    std::vector<std::string> f;
    size_t pos = 0;
    for (;;) {
      size_t end = s.find(',', pos);
      f.push_back(trim(s.substr(pos, (std::string::npos == end) ? std::string::npos : end - pos)));
      if (std::string::npos == end) {
        break;
      }
      pos = end + 1;
    }
    if (f.size() < 3) {
      err = "an event is head,class,type,obid,datetime,timestamp,GUID,data... (at least head,class,type)";
      return false;
    }
    int64_t v;
    if (!readInt(json(f[0].empty() ? "0" : f[0]), 0, 0xFFFF, v)) {
      err = "bad head '" + f[0] + "'";
      return false;
    }
    ev.head = static_cast<uint16_t>(v);
    if (!readInt(json(f[1]), 0, 0xFFFF, v)) {
      err = "bad class '" + f[1] + "'";
      return false;
    }
    ev.vscp_class = static_cast<uint16_t>(v);
    if (!readInt(json(f[2]), 0, 0xFFFF, v)) {
      err = "bad type '" + f[2] + "'";
      return false;
    }
    ev.vscp_type = static_cast<uint16_t>(v);
    if ((f.size() > 3) && !f[3].empty()) {
      if (!readInt(json(f[3]), 0, 0xFFFFFFFF, v)) {
        err = "bad obid '" + f[3] + "'";
        return false;
      }
      ev.obid = static_cast<uint32_t>(v);
    }
    if ((f.size() > 4) && !f[4].empty()) {
      if (!parseDateTime(f[4], ev)) {
        err = "bad datetime '" + f[4] + "'";
        return false;
      }
      bDate = true;
    }
    uint32_t ts = 0;
    if ((f.size() > 5) && !f[5].empty()) {
      if (!readInt(json(f[5]), 0, 0xFFFFFFFF, v)) {
        err = "bad timestamp '" + f[5] + "'";
        return false;
      }
      ts = static_cast<uint32_t>(v);
    }
    memcpy(ev.GUID, driverGuid, 16);
    if ((f.size() > 6) && !f[6].empty() && ("-" != f[6])) {
      if (!parseGuid(f[6], ev.GUID)) {
        err = "bad GUID '" + f[6] + "'";
        return false;
      }
    }
    for (size_t i = 7; i < f.size(); i++) {
      if (f[i].empty() && (i == f.size() - 1)) {
        break;
      }
      if (!readInt(json(f[i]), 0, 255, v)) {
        err = "bad data byte '" + f[i] + "'";
        return false;
      }
      data.push_back(static_cast<uint8_t>(v));
    }
    if (bDate) {
      ev.timestamp = ts;
    }
  }

  if (data.size() > VSCP_LEVEL2_MAXDATA) {
    err = "more than 512 data bytes";
    return false;
  }
  if ((ev.vscp_class < 512) && (data.size() > 8)) {
    err = "a Level I event (class < 512) has at most 8 data bytes";
    return false;
  }
  if (pbDated) {
    *pbDated = bDate;
  }
  if (!bDate) {
    uint16_t head = ev.head;
    stampNow(ev);
    ev.head = head & static_cast<uint16_t>(~VSCP_HEADER16_FRAME_VERSION_MASK);
  }
  else {
    ev.head &= static_cast<uint16_t>(~VSCP_HEADER16_FRAME_VERSION_MASK);
  }
  ev.sizeData = static_cast<uint16_t>(data.size());
  ev.pdata    = nullptr;
  if (!data.empty()) {
    ev.pdata = new uint8_t[data.size()];
    memcpy(ev.pdata, data.data(), data.size());
  }
  return true;
}

bool
splitCommand(const std::string &cmd, std::vector<std::string> &args, std::string &err)
{
  args.clear();
  std::string cur;
  bool bIn   = false;
  char quote = 0;
  for (size_t i = 0; i < cmd.size(); i++) {
    char c = cmd[i];
    if (quote) {
      if (c == quote) {
        quote = 0;
      }
      else if (('\\' == c) && ('"' == quote) && (i + 1 < cmd.size()) && (('"' == cmd[i + 1]) || ('\\' == cmd[i + 1]))) {
        cur += cmd[++i];
      }
      else {
        cur += c;
      }
      continue;
    }
    if (('"' == c) || ('\'' == c)) {
      quote = c;
      bIn   = true;
      continue;
    }
    if ((' ' == c) || ('\t' == c)) {
      if (bIn) {
        args.push_back(cur);
        cur.clear();
        bIn = false;
      }
      continue;
    }
    cur += c;
    bIn = true;
  }
  if (quote) {
    err = "a quote is not closed";
    return false;
  }
  if (bIn) {
    args.push_back(cur);
  }
  if (args.empty()) {
    err = "no program is given";
    return false;
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// Template
//

bool
Template::compile(const std::string &text, std::string &err)
{
  m_text = text;
  m_parts.clear();
  m_bConstant = true;
  size_t pos  = 0;
  std::string lit;
  while (pos < text.size()) {
    size_t open = text.find("{{", pos);
    if (std::string::npos == open) {
      lit += text.substr(pos);
      break;
    }
    lit += text.substr(pos, open - pos);
    size_t close = text.find("}}", open + 2);
    if (std::string::npos == close) {
      err = "'{{' without '}}'";
      return false;
    }
    std::string name = lower(trim(text.substr(open + 2, close - open - 2)));
    Part p;
    if ((name.size() > 6) && (0 == name.compare(0, 5, "data[")) && (']' == name.back())) {
      int64_t n;
      if (!readInt(json(name.substr(5, name.size() - 6)), 0, VSCP_LEVEL2_MAXDATA - 1, n)) {
        err = "bad field {{" + name + "}}";
        return false;
      }
      p.field = F_DATAN;
      p.param = static_cast<int>(n);
    }
    else {
      for (const auto &f : s_fields) {
        if (name == f.name) {
          p.field = f.field;
          break;
        }
      }
      if (p.field < 0) {
        err = "unknown field {{" + name + "}}";
        return false;
      }
    }
    if (!lit.empty()) {
      Part l;
      l.literal = lit;
      m_parts.push_back(l);
      lit.clear();
    }
    m_parts.push_back(p);
    m_bConstant = false;
    pos         = close + 2;
  }
  if (!lit.empty()) {
    Part l;
    l.literal = lit;
    m_parts.push_back(l);
  }
  return true;
}

static std::string
numberText(double v)
{
  char buf[40];
  snprintf(buf, sizeof(buf), "%.10g", v);
  return buf;
}

std::string
expand(const Template &t, EventContext &ctx, const std::string &row, const uint8_t *driverGuid)
{
  if (t.isConstant()) {
    return t.text();
  }
  const vscpEvent *pev = ctx.pev;
  std::string out;
  char buf[48];
  for (const Template::Part &p : t.parts()) {
    if (p.field < 0) {
      out += p.literal;
      continue;
    }
    const measurement *m = nullptr;
    switch (p.field) {
      case F_CLASS:
        out += std::to_string(pev->vscp_class);
        break;
      case F_TYPE:
        out += std::to_string(pev->vscp_type);
        break;
      case F_HEAD:
        out += std::to_string(pev->head);
        break;
      case F_PRIORITY:
        out += std::to_string((pev->head & VSCP_HEADER_PRIORITY_MASK) >> 5);
        break;
      case F_OBID:
        out += std::to_string(pev->obid);
        break;
      case F_TIMESTAMP:
        out += std::to_string(eventTimestamp(pev));
        break;
      case F_SIZEDATA:
        out += std::to_string(pev->sizeData);
        break;
      case F_GUID:
        out += guidToString(pev->GUID);
        break;
      case F_NICKNAME:
        out += std::to_string(pev->GUID[15]);
        break;
      case F_DATA:
      case F_DATAHEX:
        for (uint16_t i = 0; (i < pev->sizeData) && pev->pdata; i++) {
          if (i) {
            out += ',';
          }
          if (F_DATA == p.field) {
            out += std::to_string(pev->pdata[i]);
          }
          else {
            snprintf(buf, sizeof(buf), "0x%02X", pev->pdata[i]);
            out += buf;
          }
        }
        break;
      case F_DATAN:
        if (pev->pdata && (p.param < pev->sizeData)) {
          out += std::to_string(pev->pdata[p.param]);
        }
        break;
      case F_DATETIME:
        out += eventDateTime(pev);
        break;
      case F_VALUE:
      case F_UNIT:
      case F_SENSORINDEX:
      case F_INDEX:
      case F_ZONE:
      case F_SUBZONE:
      case F_MEASTYPE:
        m = ctx.measurementOf();
        if (nullptr != m) {
          switch (p.field) {
            case F_VALUE:
              out += numberText(m->value);
              break;
            case F_UNIT:
              out += std::to_string(m->unit);
              break;
            case F_SENSORINDEX:
              out += std::to_string(m->sensorIndex);
              break;
            case F_INDEX:
              out += std::to_string(m->index);
              break;
            case F_ZONE:
              out += std::to_string(m->zone);
              break;
            case F_SUBZONE:
              out += std::to_string(m->subzone);
              break;
            default:
              out += std::to_string(m->measType);
              break;
          }
        }
        break;
      case F_EVENT:
        out += ctx.eventString();
        break;
      case F_JSON:
        out += ctx.eventJson();
        break;
      case F_ROW:
        out += row;
        break;
      case F_DRIVERGUID:
        out += guidToString(driverGuid);
        break;
      case F_NOW: {
        time_t tt = static_cast<time_t>(ctx.now);
        struct tm tmv;
#ifdef _WIN32
        gmtime_s(&tmv, &tt);
#else
        gmtime_r(&tt, &tmv);
#endif
        snprintf(buf,
                 sizeof(buf),
                 "%04d-%02d-%02dT%02d:%02d:%02dZ",
                 tmv.tm_year + 1900,
                 tmv.tm_mon + 1,
                 tmv.tm_mday,
                 tmv.tm_hour,
                 tmv.tm_min,
                 tmv.tm_sec);
        out += buf;
      } break;
      case F_UNIXTIME:
        out += std::to_string(static_cast<int64_t>(ctx.now));
        break;
      default:
        break;
    }
  }
  return out;
}

///////////////////////////////////////////////////////////////////////////////
// EventContext
//

const measurement *
EventContext::measurementOf(void)
{
  if (!bMeasDone) {
    bMeasDone = true;
    bMeasOk   = decodeMeasurement(pev->vscp_class, pev->vscp_type, pev->pdata, pev->pdata ? pev->sizeData : 0, meas);
  }
  return bMeasOk ? &meas : nullptr;
}

void
EventContext::localTime(void)
{
  if (bTimeDone) {
    return;
  }
  bTimeDone = true;
  time_t tt = static_cast<time_t>(now);
  struct tm tmv;
#ifdef _WIN32
  localtime_s(&tmv, &tt);
#else
  localtime_r(&tt, &tmv);
#endif
  minuteOfDay = tmv.tm_hour * 60 + tmv.tm_min;
  weekday     = (tmv.tm_wday + 6) % 7;
  date        = static_cast<int64_t>(tmv.tm_year + 1900) * 10000 + (tmv.tm_mon + 1) * 100 + tmv.tm_mday;
}

const std::string &
EventContext::eventString(void)
{
  if (!bStringDone) {
    bStringDone = true;
    str         = eventToString(pev);
  }
  return str;
}

const std::string &
EventContext::eventJson(void)
{
  if (!bJsonDone) {
    bJsonDone = true;
    jsonText  = eventToJson(pev).dump();
  }
  return jsonText;
}

///////////////////////////////////////////////////////////////////////////////
// Matrix
//

// "06:30" -> minutes
static bool
readClock(const json &j, int &minutes)
{
  if (!j.is_string()) {
    return false;
  }
  int h, m;
  char extra;
  std::string s = trim(j.get<std::string>());
  if (2 != sscanf(s.c_str(), "%d:%d%c", &h, &m, &extra)) {
    return false;
  }
  if ((h < 0) || (h > 24) || (m < 0) || (m > 59) || ((24 == h) && m)) {
    return false;
  }
  minutes = h * 60 + m;
  return true;
}

static bool
readDate(const json &j, int64_t &date)
{
  if (!j.is_string()) {
    return false;
  }
  int y, mo, d;
  char extra;
  if (3 != sscanf(trim(j.get<std::string>()).c_str(), "%d-%d-%d%c", &y, &mo, &d, &extra)) {
    return false;
  }
  if ((mo < 1) || (mo > 12) || (d < 1) || (d > 31)) {
    return false;
  }
  date = static_cast<int64_t>(y) * 10000 + mo * 100 + d;
  return true;
}

static int
dayIndex(const std::string &s)
{
  static const char *days[] = { "mon", "tue", "wed", "thu", "fri", "sat", "sun" };
  std::string d = lower(trim(s));
  for (int i = 0; i < 7; i++) {
    if (0 == d.compare(0, 3, days[i]) && (d.size() >= 3)) {
      return i;
    }
  }
  return -1;
}

static bool
readWeekdays(const json &j, uint8_t &mask)
{
  std::vector<std::string> items;
  if (j.is_array()) {
    for (const json &e : j) {
      if (!e.is_string()) {
        return false;
      }
      items.push_back(e.get<std::string>());
    }
  }
  else if (j.is_string()) {
    std::string s = j.get<std::string>();
    size_t pos    = 0;
    for (;;) {
      size_t end = s.find(',', pos);
      items.push_back(s.substr(pos, (std::string::npos == end) ? std::string::npos : end - pos));
      if (std::string::npos == end) {
        break;
      }
      pos = end + 1;
    }
  }
  else {
    return false;
  }
  mask = 0;
  for (const std::string &item : items) {
    size_t dash = item.find('-');
    if (std::string::npos != dash) {
      int a = dayIndex(item.substr(0, dash));
      int b = dayIndex(item.substr(dash + 1));
      if ((a < 0) || (b < 0)) {
        return false;
      }
      for (int i = a;; i = (i + 1) % 7) {
        mask |= static_cast<uint8_t>(1 << i);
        if (i == b) {
          break;
        }
      }
    }
    else {
      int a = dayIndex(item);
      if (a < 0) {
        return false;
      }
      mask |= static_cast<uint8_t>(1 << a);
    }
  }
  return 0 != mask;
}

static bool
readByteCond(const json &e, uint16_t defIndex, ByteCond &c, std::string &err)
{
  int64_t v;
  c       = ByteCond{};
  c.index = defIndex;
  if (!e.is_object()) {
    if (!readInt(e, 0, 255, v)) {
      err = "a data byte must be 0-255, null (any) or an object";
      return false;
    }
    c.value = static_cast<uint8_t>(v);
    return true;
  }
  if (e.contains("index")) {
    if (!readInt(e["index"], 0, VSCP_LEVEL2_MAXDATA - 1, v)) {
      err = "data 'index' must be 0-511";
      return false;
    }
    c.index = static_cast<uint16_t>(v);
  }
  if (e.contains("mask")) {
    if (!readInt(e["mask"], 0, 255, v)) {
      err = "data 'mask' must be 0-255";
      return false;
    }
    c.mask = static_cast<uint8_t>(v);
  }
  if (e.contains("op") && !readOp(e["op"], c.op)) {
    err = "data 'op' must be ==, !=, <, <=, >, >= or &";
    return false;
  }
  if (e.contains("value")) {
    if (!readInt(e["value"], 0, 255, v)) {
      err = "data 'value' must be 0-255";
      return false;
    }
    c.value = static_cast<uint8_t>(v);
  }
  else if (CmpOp::ANY_BITS != c.op) {
    err = "data needs a 'value'";
    return false;
  }
  return true;
}

static bool
readOptInt(const json &j, const char *name, int64_t max, int &out, std::string &err)
{
  if (!j.contains(name)) {
    return true;
  }
  int64_t v;
  if (!readInt(j[name], 0, max, v)) {
    err = std::string("'") + name + "' must be 0-" + std::to_string(max);
    return false;
  }
  out = static_cast<int>(v);
  return true;
}

static bool
parseRow(const json &jr, size_t n, const std::vector<std::string> &scriptNames, Row &r, std::string &err)
{
  if (!jr.is_object()) {
    err = "a row must be an object";
    return false;
  }
  r.name = jr.value("name", "row" + std::to_string(n + 1));
  if (jr.contains("enable")) {
    if (!jr["enable"].is_boolean()) {
      err = "'enable' must be true or false";
      return false;
    }
    r.bEnable = jr["enable"].get<bool>();
  }
  if (jr.contains("class") && !readRanges(jr["class"], 0xFFFF, r.classes)) {
    err = "'class' must be a number, a range like \"60-64\", a list of them or \"*\"";
    return false;
  }
  if (jr.contains("type") && !readRanges(jr["type"], 0xFFFF, r.types)) {
    err = "'type' must be a number, a range like \"1-3\", a list of them or \"*\"";
    return false;
  }
  if (jr.contains("priority")) {
    std::vector<std::pair<uint16_t, uint16_t>> pr;
    if (!readRanges(jr["priority"], 7, pr) || (pr.size() > 1)) {
      err = "'priority' must be 0-7 or a range like \"0-3\"";
      return false;
    }
    if (!pr.empty()) {
      r.priorityMin = static_cast<uint8_t>(pr[0].first);
      r.priorityMax = static_cast<uint8_t>(pr[0].second);
    }
  }
  int64_t v;
  if (jr.contains("head-mask")) {
    if (!readInt(jr["head-mask"], 0, 0xFFFF, v)) {
      err = "'head-mask' must be 0-65535";
      return false;
    }
    r.headMask = static_cast<uint16_t>(v);
    if (!jr.contains("head") || !readInt(jr["head"], 0, 0xFFFF, v)) {
      err = "'head-mask' needs 'head' (0-65535)";
      return false;
    }
    r.headValue = static_cast<uint16_t>(v & r.headMask);
  }
  if (jr.contains("guid")) {
    uint8_t g[16], m[16];
    if (!jr["guid"].is_string() || !parseGuid(jr["guid"].get<std::string>(), g)) {
      err = "'guid' must be 16 bytes like \"FF:FF:...:01\"";
      return false;
    }
    memset(m, 0xFF, 16);
    if (jr.contains("guid-mask") &&
        (!jr["guid-mask"].is_string() || !parseGuid(jr["guid-mask"].get<std::string>(), m))) {
      err = "'guid-mask' must be 16 bytes like \"FF:FF:...:00\"";
      return false;
    }
    for (int i = 0; i < 16; i++) {
      g[i] &= m[i];
    }
    r.bGuid       = true;
    r.guid[0]     = load64(g);
    r.guid[1]     = load64(g + 8);
    r.guidMask[0] = load64(m);
    r.guidMask[1] = load64(m + 8);
  }
  if (jr.contains("obid")) {
    if (!readInt(jr["obid"], 0, 0xFFFFFFFF, v)) {
      err = "'obid' must be 0-4294967295";
      return false;
    }
    r.bObid = true;
    r.obid  = static_cast<uint32_t>(v);
  }
  if (jr.contains("size-min")) {
    if (!readInt(jr["size-min"], 0, VSCP_LEVEL2_MAXDATA, v)) {
      err = "'size-min' must be 0-512";
      return false;
    }
    r.sizeMin = static_cast<uint16_t>(v);
  }
  if (jr.contains("size-max")) {
    if (!readInt(jr["size-max"], 0, VSCP_LEVEL2_MAXDATA, v)) {
      err = "'size-max' must be 0-512";
      return false;
    }
    r.sizeMax = static_cast<uint16_t>(v);
  }
  if (jr.contains("data")) {
    if (!jr["data"].is_array()) {
      err = "'data' must be an array";
      return false;
    }
    uint16_t pos = 0;
    for (const json &e : jr["data"]) {
      if (e.is_null() || (e.is_string() && ("*" == e.get<std::string>()))) {
        pos++;
        continue;
      }
      ByteCond c;
      if (!readByteCond(e, pos, c, err)) {
        return false;
      }
      r.data.push_back(c);
      pos = static_cast<uint16_t>(c.index + 1);
    }
  }
  if (jr.contains("measurement")) {
    const json &jm = jr["measurement"];
    if (!jm.is_object()) {
      err = "'measurement' must be an object";
      return false;
    }
    r.bMeasurement = true;
    if (!readOptInt(jm, "sensor-index", 255, r.sensorIndex, err) || !readOptInt(jm, "unit", 255, r.unit, err) ||
        !readOptInt(jm, "index", 255, r.index, err) || !readOptInt(jm, "zone", 255, r.zone, err) ||
        !readOptInt(jm, "subzone", 255, r.subzone, err)) {
      return false;
    }
    if (jm.contains("value")) {
      const json &jv = jm["value"];
      if (!jv.is_object() || !jv.contains("value") || !jv["value"].is_number()) {
        err = "measurement 'value' must be like { \"op\" : \">\", \"value\" : 25 }";
        return false;
      }
      r.bValue = true;
      r.value  = jv["value"].get<double>();
      if (jv.contains("op") && (!readOp(jv["op"], r.valueOp) || (CmpOp::ANY_BITS == r.valueOp))) {
        err = "measurement value 'op' must be ==, !=, <, <=, > or >=";
        return false;
      }
      if (jv.contains("hysteresis")) {
        if (!jv["hysteresis"].is_number() || (jv["hysteresis"].get<double>() < 0)) {
          err = "'hysteresis' must be 0 or more";
          return false;
        }
        r.bEdge      = true;
        r.hysteresis = jv["hysteresis"].get<double>();
      }
    }
  }
  if (jr.contains("time")) {
    const json &jt = jr["time"];
    if (!jt.is_object()) {
      err = "'time' must be an object";
      return false;
    }
    r.time.bEnable = true;
    if (jt.contains("from") && !readClock(jt["from"], r.time.from)) {
      err = "time 'from' must be like \"06:30\"";
      return false;
    }
    if (jt.contains("to") && !readClock(jt["to"], r.time.to)) {
      err = "time 'to' must be like \"22:00\"";
      return false;
    }
    if (jt.contains("weekdays") && !readWeekdays(jt["weekdays"], r.time.weekdays)) {
      err = "'weekdays' must be like \"mon-fri\" or [\"sat\", \"sun\"]";
      return false;
    }
    if (jt.contains("date-from") && !readDate(jt["date-from"], r.time.dateFrom)) {
      err = "'date-from' must be like \"2026-12-24\"";
      return false;
    }
    if (jt.contains("date-to") && !readDate(jt["date-to"], r.time.dateTo)) {
      err = "'date-to' must be like \"2026-12-26\"";
      return false;
    }
  }
  if (jr.contains("min-interval") && !parseSeconds(jr["min-interval"], r.minInterval)) {
    err = "'min-interval' must be a time like \"10s\" or seconds";
    return false;
  }
  if (jr.contains("stop")) {
    if (!jr["stop"].is_boolean()) {
      err = "'stop' must be true or false";
      return false;
    }
    r.bStop = jr["stop"].get<bool>();
  }

  // The action
  std::string action = lower(trim(jr.value("action", "")));
  if (jr.contains("argument") && !jr["argument"].is_string()) {
    err = "'argument' must be a text";
    return false;
  }
  r.argument = jr.value("argument", "");
  if (("send-event" == action) || ("send" == action)) {
    r.action = ActionType::SEND_EVENT;
    if (!r.tmpl.compile(r.argument, err)) {
      return false;
    }
    r.bForward = ("{{event}}" == trim(r.argument));
    if (r.tmpl.isConstant()) {
      vscpEvent ev;
      uint8_t zero[16] = { 0 };
      if (!parseEvent(r.argument, zero, ev, err)) {
        err = "send-event: " + err;
        return false;
      }
      delete[] ev.pdata;
    }
  }
  else if ("log" == action) {
    r.action = ActionType::LOG;
    if (!r.tmpl.compile(r.argument, err)) {
      return false;
    }
  }
  else if ("program" == action) {
    r.action = ActionType::PROGRAM;
    std::vector<std::string> args;
    if (!splitCommand(r.argument, args, err)) {
      err = "program: " + err;
      return false;
    }
    for (const std::string &a : args) {
      Template t;
      if (!t.compile(a, err)) {
        return false;
      }
      r.argv.push_back(t);
    }
  }
  else if (("library" == action) || ("dll" == action)) {
    r.action  = ActionType::LIBRARY;
    size_t s1 = r.argument.find(';');
    size_t s2 = (std::string::npos == s1) ? std::string::npos : r.argument.find(';', s1 + 1);
    if (std::string::npos == s1) {
      err = "library: the argument is \"path;function\" or \"path;function;text\"";
      return false;
    }
    r.target   = trim(r.argument.substr(0, s1));
    r.function = trim(r.argument.substr(s1 + 1, (std::string::npos == s2) ? std::string::npos : s2 - s1 - 1));
    if (r.target.empty() || r.function.empty()) {
      err = "library: the argument is \"path;function\" or \"path;function;text\"";
      return false;
    }
    if (!r.tmpl.compile((std::string::npos == s2) ? "" : r.argument.substr(s2 + 1), err)) {
      return false;
    }
  }
  else if (("script" == action) || ("javascript" == action)) {
    r.action    = ActionType::SCRIPT;
    size_t semi = r.argument.find(';');
    std::string name = trim(r.argument.substr(0, semi));
    auto it          = std::find(scriptNames.begin(), scriptNames.end(), name);
    if (it != scriptNames.end()) {
      r.scriptId = static_cast<int>(it - scriptNames.begin());
      r.target   = name;
      if (!r.tmpl.compile((std::string::npos == semi) ? "" : r.argument.substr(semi + 1), err)) {
        return false;
      }
    }
    else {
      // The argument is the code
      if (trim(r.argument).empty()) {
        err = "script: the argument names a script in 'scripts', or is JavaScript code";
        return false;
      }
      r.scriptId = -1;
      r.tmpl.compile("", err);
    }
  }
  else {
    err = "'action' must be send-event, log, program, library or script";
    return false;
  }
  return true;
}

bool
Matrix::load(const json &rows, const std::vector<std::string> &scriptNames, std::string &err)
{
  m_rows.clear();
  m_cache.clear();
  if (rows.is_null()) {
    return true;
  }
  if (!rows.is_array()) {
    err = "'rows' must be an array";
    return false;
  }
  for (size_t i = 0; i < rows.size(); i++) {
    Row r;
    if (!parseRow(rows[i], i, scriptNames, r, err)) {
      std::string name = (rows[i].is_object() && rows[i].contains("name") && rows[i]["name"].is_string())
                           ? " ('" + rows[i]["name"].get<std::string>() + "')"
                           : "";
      err = "row " + std::to_string(i + 1) + name + ": " + err;
      m_rows.clear();
      return false;
    }
    for (const Row &o : m_rows) {
      if (o.name == r.name) {
        err = "two rows are named '" + r.name + "'";
        m_rows.clear();
        return false;
      }
    }
    m_rows.push_back(std::move(r));
  }
  return true;
}

Row *
Matrix::find(const std::string &name)
{
  for (Row &r : m_rows) {
    if (r.name == name) {
      return &r;
    }
  }
  return nullptr;
}

// The rows whose class and type can match, made once for each class/type
const std::vector<uint32_t> &
Matrix::candidates(uint16_t vscpClass, uint16_t vscpType)
{
  uint32_t key = (static_cast<uint32_t>(vscpClass) << 16) | vscpType;
  auto it      = m_cache.find(key);
  if (it != m_cache.end()) {
    return it->second;
  }
  if (m_cache.size() >= 65536) {
    m_cache.clear();
  }
  std::vector<uint32_t> list;
  for (uint32_t i = 0; i < m_rows.size(); i++) {
    if (inRanges(m_rows[i].classes, vscpClass) && inRanges(m_rows[i].types, vscpType)) {
      list.push_back(i);
    }
  }
  return m_cache.emplace(key, std::move(list)).first->second;
}

// All but class, type and the measurement value
bool
Matrix::matchRest(Row &r, EventContext &ctx)
{
  const vscpEvent *pev = ctx.pev;
  uint8_t prio         = static_cast<uint8_t>((pev->head & VSCP_HEADER_PRIORITY_MASK) >> 5);
  if ((prio < r.priorityMin) || (prio > r.priorityMax)) {
    return false;
  }
  if ((pev->head & r.headMask) != r.headValue) {
    return false;
  }
  if (r.bGuid) {
    if (((load64(pev->GUID) & r.guidMask[0]) != r.guid[0]) || ((load64(pev->GUID + 8) & r.guidMask[1]) != r.guid[1])) {
      return false;
    }
  }
  if (r.bObid && (pev->obid != r.obid)) {
    return false;
  }
  uint16_t size = pev->pdata ? pev->sizeData : 0;
  if ((size < r.sizeMin) || (size > r.sizeMax)) {
    return false;
  }
  for (const ByteCond &c : r.data) {
    if (c.index >= size) {
      return false;
    }
    uint8_t b = pev->pdata[c.index] & c.mask;
    if (CmpOp::ANY_BITS == c.op) {
      if (0 == (b & (c.value ? c.value : 0xFF))) {
        return false;
      }
    }
    else if (!compare(c.op, b, c.value)) {
      return false;
    }
  }
  if (r.bMeasurement) {
    const measurement *m = ctx.measurementOf();
    if (nullptr == m) {
      return false;
    }
    if (((r.sensorIndex >= 0) && (m->sensorIndex != r.sensorIndex)) || ((r.unit >= 0) && (m->unit != r.unit)) ||
        ((r.index >= 0) && (m->index != r.index)) || ((r.zone >= 0) && (m->zone != r.zone)) ||
        ((r.subzone >= 0) && (m->subzone != r.subzone))) {
      return false;
    }
  }
  if (r.time.bEnable) {
    ctx.localTime();
    if (!(r.time.weekdays & (1 << ctx.weekday))) {
      return false;
    }
    if (r.time.from <= r.time.to) {
      if ((ctx.minuteOfDay < r.time.from) || (ctx.minuteOfDay >= r.time.to)) {
        return false;
      }
    }
    else if ((ctx.minuteOfDay < r.time.from) && (ctx.minuteOfDay >= r.time.to)) {
      return false;
    }
    if ((r.time.dateFrom && (ctx.date < r.time.dateFrom)) || (r.time.dateTo && (ctx.date > r.time.dateTo))) {
      return false;
    }
  }
  return true;
}

size_t
Matrix::match(EventContext &ctx, const std::function<void(Row &, EventContext &)> &fire)
{
  size_t n                          = 0;
  const std::vector<uint32_t> &list = candidates(ctx.pev->vscp_class, ctx.pev->vscp_type);
  for (uint32_t i : list) {
    Row &r = m_rows[i];
    if (!r.bEnable || !matchRest(r, ctx)) {
      continue;
    }
    bool bRearm = false;
    if (r.bValue) {
      double v  = ctx.meas.value;
      bool cond = compare(r.valueOp, v, r.value);
      if (r.bEdge) {
        if (!r.bArmed) {
          // Armed again when the value is back past the hysteresis
          switch (r.valueOp) {
            case CmpOp::GT:
              r.bArmed = v <= (r.value - r.hysteresis);
              break;
            case CmpOp::GE:
              r.bArmed = v < (r.value - r.hysteresis);
              break;
            case CmpOp::LT:
              r.bArmed = v >= (r.value + r.hysteresis);
              break;
            case CmpOp::LE:
              r.bArmed = v > (r.value + r.hysteresis);
              break;
            default:
              r.bArmed = !cond;
              break;
          }
          continue;
        }
        if (!cond) {
          continue;
        }
        bRearm = true;
      }
      else if (!cond) {
        continue;
      }
    }
    r.matches++;
    if ((r.minInterval > 0) && ((ctx.now - r.lastFired) < r.minInterval)) {
      continue;
    }
    if (bRearm) {
      r.bArmed = false;
    }
    r.lastFired = ctx.now;
    r.fired++;
    n++;
    fire(r, ctx);
    if (r.bStop) {
      break;
    }
  }
  return n;
}

} // namespace dm
