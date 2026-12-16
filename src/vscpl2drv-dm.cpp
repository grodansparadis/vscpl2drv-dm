// vscpl2drv-dm.cpp
//
// The VSCP Level II driver interface of the decision matrix driver.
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

#include <map>
#include <mutex>
#include <string>

#include <canal.h>
#include <vscp.h>

#include "dm.h"
#include "version.h"

#ifdef _WIN32
#define DRV_EXPORT extern "C" __declspec(dllexport)
#else
#define DRV_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#define VSCP_DLL_VENDOR "the VSCP Project, Sweden, https://www.vscp.org"

// Handles start here, so 0 is never a valid handle
#define HANDLE_BASE 1681

static std::mutex g_mapMutex;
static std::map<long, CDmDrv *> g_ifMap;

static long
addDriverObject(CDmDrv *pObj)
{
  std::lock_guard<std::mutex> lock(g_mapMutex);
  long h = HANDLE_BASE;
  while (g_ifMap.count(h)) {
    h++;
  }
  g_ifMap[h] = pObj;
  return h;
}

static CDmDrv *
getDriverObject(long h)
{
  std::lock_guard<std::mutex> lock(g_mapMutex);
  auto it = g_ifMap.find(h);
  return (it == g_ifMap.end()) ? nullptr : it->second;
}

static CDmDrv *
removeDriverObject(long h)
{
  std::lock_guard<std::mutex> lock(g_mapMutex);
  auto it = g_ifMap.find(h);
  if (it == g_ifMap.end()) {
    return nullptr;
  }
  CDmDrv *pObj = it->second;
  g_ifMap.erase(it);
  return pObj;
}

///////////////////////////////////////////////////////////////////////////////
// VSCPOpen
//
// pPathConfig: path to the JSON configuration file (or the JSON itself)
// pguid: the driver's GUID, 16 bytes
//

DRV_EXPORT long
VSCPOpen(const char *pPathConfig, const char *pguid)
{
  if (nullptr == pPathConfig) {
    return 0;
  }

  CDmDrv *pObj = new CDmDrv();
  if (VSCP_ERROR_SUCCESS != pObj->open(pPathConfig, reinterpret_cast<const uint8_t *>(pguid))) {
    delete pObj;
    return 0;
  }

  return addDriverObject(pObj);
}

///////////////////////////////////////////////////////////////////////////////
// VSCPClose
//

DRV_EXPORT int
VSCPClose(long handle)
{
  CDmDrv *pObj = removeDriverObject(handle);
  if (nullptr == pObj) {
    return CANAL_ERROR_PARAMETER;
  }
  pObj->close();
  delete pObj;
  return CANAL_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// VSCPWrite
//

DRV_EXPORT int
VSCPWrite(long handle, const vscpEvent *pEvent, unsigned long timeout)
{
  (void) timeout;
  CDmDrv *pObj = getDriverObject(handle);
  if (nullptr == pObj) {
    return CANAL_ERROR_PARAMETER;
  }
  if (nullptr == pEvent) {
    return CANAL_ERROR_PARAMETER;
  }
  pObj->eventFromHost(pEvent);
  return CANAL_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// VSCPRead
//
// The event's pdata is allocated with new[]: the caller deletes it.
//

DRV_EXPORT int
VSCPRead(long handle, vscpEvent *pEvent, unsigned long timeout)
{
  if (nullptr == pEvent) {
    return CANAL_ERROR_PARAMETER;
  }
  CDmDrv *pObj = getDriverObject(handle);
  if (nullptr == pObj) {
    return CANAL_ERROR_PARAMETER;
  }
  return pObj->readEvent(pEvent, timeout);
}

///////////////////////////////////////////////////////////////////////////////
// VSCPGetVersion
//
// major << 24 | minor << 16 | release << 8 | build. The year is given as two
// digits (2026.12.1 is 26.12.1.0), so the value fits in 32 bits.
//

DRV_EXPORT unsigned long
VSCPGetVersion(void)
{
  return (static_cast<unsigned long>(VSCPL2DRV_DM_MAJOR_VERSION % 100) << 24) |
         (static_cast<unsigned long>(VSCPL2DRV_DM_MINOR_VERSION & 0xFF) << 16) |
         (static_cast<unsigned long>(VSCPL2DRV_DM_PATCH_VERSION & 0xFF) << 8);
}

///////////////////////////////////////////////////////////////////////////////
// VSCPGetVendorString
//

DRV_EXPORT const char *
VSCPGetVendorString(void)
{
  return VSCP_DLL_VENDOR;
}
