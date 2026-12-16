// measurement.cpp
//
// Decode the value of any VSCP measurement event.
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

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

#include "measurement.h"

// Level I class families (the base class, X1-X4 follow it)
#define FAMILY_MEASUREMENT   10 // 10-14: coding byte
#define FAMILY_MEASUREMENT64 60 // 60-64: double
#define FAMILY_MEASUREZONE   65 // 65-69: index, zone, subzone, coding byte
#define FAMILY_MEASUREMENT32 70 // 70-74: float
#define FAMILY_SETVALUEZONE  85 // 85-89: as MEASUREZONE
#define CLASS_DATA           15 // CLASS1.DATA: coding byte

#define CLASS2_LEVEL1_OFFSET  512
#define CLASS2_MEASUREMENT_STR   1040
#define CLASS2_MEASUREMENT_FLOAT 1060

static uint64_t
readUnsigned(const uint8_t *p, size_t n)
{
  uint64_t v = 0;
  for (size_t i = 0; i < n && i < 8; i++) {
    v = (v << 8) | p[i];
  }
  return v;
}

static int64_t
readSigned(const uint8_t *p, size_t n)
{
  if (0 == n) {
    return 0;
  }
  if (n > 8) {
    n = 8;
  }
  uint64_t v = readUnsigned(p, n);
  if ((n < 8) && (p[0] & 0x80)) {
    v |= ~((uint64_t(1) << (8 * n)) - 1); // Sign extend
  }
  return static_cast<int64_t>(v);
}

static double
readFloat(const uint8_t *p)
{
  uint32_t u = static_cast<uint32_t>(readUnsigned(p, 4));
  float f;
  memcpy(&f, &u, 4);
  return f;
}

static double
readDouble(const uint8_t *p)
{
  uint64_t u = readUnsigned(p, 8);
  double d;
  memcpy(&d, &u, 8);
  return d;
}

bool
decodeCoded(const uint8_t *p, size_t size, double &value)
{
  if (size < 2) {
    return false;
  }
  const uint8_t *d = p + 1;
  size_t n         = size - 1;
  switch ((p[0] >> 5) & 7) {
    case 0: // Bits
    case 1: // Byte
      value = static_cast<double>(readUnsigned(d, n));
      return true;

    case 2: { // String (in Level I at most 7 characters)
      std::string s(reinterpret_cast<const char *>(d), n);
      char *end = nullptr;
      value     = strtod(s.c_str(), &end);
      return end != s.c_str();
    }

    case 3: // Signed integer
      value = static_cast<double>(readSigned(d, n));
      return true;

    case 4: { // Normalized: an exponent byte, then a signed integer
      if (n < 2) {
        return false;
      }
      int exp = d[0] & 0x7F;
      value   = static_cast<double>(readSigned(d + 1, n - 1)) * std::pow(10.0, (d[0] & 0x80) ? -exp : exp);
      return true;
    }

    case 5: // Single precision float
      if (n < 4) {
        return false;
      }
      value = readFloat(d);
      return std::isfinite(value);

    default:
      return false;
  }
}

bool
isMeasurementClass(uint16_t vscpClass)
{
  uint16_t c = (vscpClass >= CLASS2_LEVEL1_OFFSET && vscpClass < 1024) ? vscpClass - CLASS2_LEVEL1_OFFSET : vscpClass;
  return (c >= 10 && c <= 15) || (c >= 60 && c <= 74) || (c >= 85 && c <= 89) ||
         (CLASS2_MEASUREMENT_STR == vscpClass) || (CLASS2_MEASUREMENT_FLOAT == vscpClass);
}

bool
decodeMeasurement(uint16_t vscpClass, uint16_t vscpType, const uint8_t *pdata, size_t size, measurement &m)
{
  m             = measurement{};
  m.vscpClass   = vscpClass;
  m.vscpType    = vscpType;
  m.measType    = vscpType;

  if (nullptr == pdata) {
    return false;
  }

  // Level II measurements
  if (CLASS2_MEASUREMENT_FLOAT == vscpClass || CLASS2_MEASUREMENT_STR == vscpClass) {
    if (size < 5) {
      return false;
    }
    m.sensorIndex = pdata[0];
    m.index       = pdata[0];
    m.zone        = pdata[1];
    m.subzone     = pdata[2];
    m.unit        = pdata[3];
    m.bZone       = true;
    if (CLASS2_MEASUREMENT_FLOAT == vscpClass) {
      if (size < 12) {
        return false;
      }
      m.value = readDouble(pdata + 4);
      return std::isfinite(m.value);
    }
    std::string s(reinterpret_cast<const char *>(pdata + 4), size - 4);
    char *end = nullptr;
    m.value   = strtod(s.c_str(), &end);
    return (end != s.c_str()) && std::isfinite(m.value);
  }

  // Level I events over Level II have the GUID of the receiver first
  uint16_t c = vscpClass;
  if (c >= CLASS2_LEVEL1_OFFSET && c < 1024) {
    if (size < 16) {
      return false;
    }
    c -= CLASS2_LEVEL1_OFFSET;
    pdata += 16;
    size -= 16;
  }
  if (size > 8) {
    size = 8; // Level I data
  }

  if (CLASS_DATA == c) {
    if (size < 2) {
      return false;
    }
    m.sensorIndex = pdata[0] & 7;
    m.unit        = (pdata[0] >> 3) & 3;
    return decodeCoded(pdata, size, m.value);
  }

  int family = 0;
  for (int f : { FAMILY_MEASUREMENT, FAMILY_MEASUREMENT64, FAMILY_MEASUREZONE, FAMILY_MEASUREMENT32, FAMILY_SETVALUEZONE }) {
    if (c >= f && c <= f + 4) {
      family = f;
      break;
    }
  }
  if (0 == family) {
    return false;
  }
  m.measType = static_cast<uint16_t>(vscpType + 256 * (c - family));

  switch (family) {
    case FAMILY_MEASUREMENT:
      if (size < 2) {
        return false;
      }
      m.sensorIndex = pdata[0] & 7;
      m.unit        = (pdata[0] >> 3) & 3;
      return decodeCoded(pdata, size, m.value);

    case FAMILY_MEASUREMENT64:
      if (size < 8) {
        return false;
      }
      m.value = readDouble(pdata);
      return std::isfinite(m.value);

    case FAMILY_MEASUREMENT32:
      if (size < 4) {
        return false;
      }
      m.value = readFloat(pdata);
      return std::isfinite(m.value);

    case FAMILY_MEASUREZONE:
    case FAMILY_SETVALUEZONE:
      if (size < 5) {
        return false;
      }
      m.index       = pdata[0];
      m.zone        = pdata[1];
      m.subzone     = pdata[2];
      m.bZone       = true;
      m.sensorIndex = pdata[3] & 7;
      m.unit        = (pdata[3] >> 3) & 3;
      return decodeCoded(pdata + 3, size - 3, m.value);
  }
  return false;
}
