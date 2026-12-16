// measurement.h
//
// Decode the value of any VSCP measurement event: the Level I measurement
// classes with their data coding byte (and their X1-X4, 32-bit float, 64-bit
// double, zone and set value zone versions), the same over Level II
// (class + 512, GUID first), and CLASS2.MEASUREMENT_STR and
// CLASS2.MEASUREMENT_FLOAT.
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

#ifndef VSCPL2DRV_DM_MEASUREMENT_H
#define VSCPL2DRV_DM_MEASUREMENT_H

#include <cstddef>
#include <cstdint>

/// A decoded measurement
struct measurement {
  uint16_t vscpClass;   ///< The event's class
  uint16_t vscpType;    ///< The event's type
  uint16_t measType;    ///< The measurement type: X1-X4 classes add 256-1024
  double value;         ///< The value
  uint8_t unit;         ///< The unit (0 the default unit)
  uint8_t sensorIndex;  ///< The sensor index (coding byte, or byte 0 in Level II)
  bool bZone;           ///< index, zone and subzone are set
  uint8_t index;
  uint8_t zone;
  uint8_t subzone;
};

/*!
  Decode a measurement event
  @param vscpClass The class
  @param vscpType The type
  @param pdata The data
  @param size The size of the data
  @param m Set to the measurement
  @return true if the event is a measurement and its value could be read
*/
bool
decodeMeasurement(uint16_t vscpClass, uint16_t vscpType, const uint8_t *pdata, size_t size, measurement &m);

/*!
  Decode a value with a Level I data coding byte
  @param p The coding byte, then the value
  @param size Bytes from p
  @param value Set to the value
  @return true if the coding is a number
*/
bool
decodeCoded(const uint8_t *p, size_t size, double &value);

/*!
  Is the class a measurement class (any family)?
*/
bool
isMeasurementClass(uint16_t vscpClass);

#endif
