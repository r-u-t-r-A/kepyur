// windrv.h: kepyur's adapters and the device installation lock, read with SetupAPI / the registry.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include "windrv.h"

#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>

#include <algorithm>

namespace kp::windrv {

std::string narrow(const std::wstring &w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::wstring widen(const std::string &s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::wstring windows_dir() {
  wchar_t w[MAX_PATH];
  const UINT n = GetWindowsDirectoryW(w, MAX_PATH);
  return std::wstring(w, n);
}

namespace {

bool read_dword(HKEY root, const wchar_t *key, const wchar_t *name, DWORD &v) {
  DWORD size = sizeof v, type = 0;
  return RegGetValueW(root, key, name, RRF_RT_REG_DWORD, &type, &v, &size) == ERROR_SUCCESS;
}

// a key's REG_SZ values: name -> data
Entries read_strings(HKEY root, const wchar_t *key) {
  Entries out;
  HKEY k;
  if (RegOpenKeyExW(root, key, 0, KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return out;
  for (DWORD i = 0;; i++) {
    wchar_t name[256];
    wchar_t data[512];
    DWORD nlen = 256, dlen = sizeof data, type = 0;
    const LONG r = RegEnumValueW(k, i, name, &nlen, nullptr, &type, reinterpret_cast<BYTE *>(data), &dlen);
    if (r == ERROR_NO_MORE_ITEMS) break;
    if (r != ERROR_SUCCESS || type != REG_SZ) continue;
    data[std::min<DWORD>(dlen / sizeof(wchar_t), 511)] = 0;
    out.emplace_back(narrow(name), narrow(data));
  }
  RegCloseKey(k);
  return out;
}

std::wstring reg_prop(HDEVINFO set, SP_DEVINFO_DATA &dd, DWORD prop) {
  wchar_t buf[1024];
  DWORD type = 0;
  if (!SetupDiGetDeviceRegistryPropertyW(set, &dd, prop, &type, reinterpret_cast<BYTE *>(buf), sizeof buf - 4, nullptr))
    return {};
  buf[1023] = 0;
  return buf;  // a MULTI_SZ: its first string
}

/** The text at the start of a file in %windir%\\INF ("oem12.inf"): enough for the package marker. */
std::string inf_head(const std::wstring &inf) {
  if (inf.empty() || inf.find_first_of(L"\\/") != std::wstring::npos) return {};
  std::string head(4096, '\0');
  HANDLE f = CreateFileW((windows_dir() + L"\\INF\\" + inf).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return {};
  DWORD got = 0;
  ReadFile(f, head.data(), static_cast<DWORD>(head.size()), &got, nullptr);
  CloseHandle(f);
  head.resize(got);
  return head;
}

}  // namespace

bool is_package_file(const std::wstring &inf, uint16_t vid, uint16_t pid) { return is_package(inf_head(inf), vid, pid); }

Lock read_lock() {
  Lock l;
  DWORD v = 0;
  l.on = read_dword(HKEY_LOCAL_MACHINE, kRestrictionsKey, L"DenyDeviceIDs", v) && v == 1;
  l.retroactive = read_dword(HKEY_LOCAL_MACHINE, kRestrictionsKey, L"DenyDeviceIDsRetroactive", v) && v == 1;
  l.entries = read_strings(HKEY_LOCAL_MACHINE, kDenyListKey);
  for (const auto &[name, data] : read_strings(HKEY_LOCAL_MACHINE, kOursKey))
    if (name.rfind("USB\\", 0) == 0) l.ours.push_back(name);
  l.set_flag = read_dword(HKEY_LOCAL_MACHINE, kOursKey, L"SetFlag", v) && v == 1;
  return l;
}

std::vector<Device> adapters(const Lock &lock, bool present_only) {
  std::vector<Device> out;
  HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | (present_only ? DIGCF_PRESENT : 0));
  if (set == INVALID_HANDLE_VALUE) return out;
  SP_DEVINFO_DATA dd{};
  dd.cbSize = sizeof dd;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dd); i++) {
    wchar_t id[MAX_DEVICE_ID_LEN + 1];
    if (!SetupDiGetDeviceInstanceIdW(set, &dd, id, MAX_DEVICE_ID_LEN, nullptr)) continue;
    Device d;
    d.instance = narrow(id);
    if (!parse_vid_pid(d.instance, d.vid, d.pid) || !ours(d.vid, d.pid)) continue;
    // a composite device's interfaces ("USB\VID_x&PID_y&MI_00\...") are not the adapter
    if (upper(d.instance).find("&MI_") != std::string::npos) continue;
    d.service = narrow(reg_prop(set, dd, SPDRP_SERVICE));
    d.name = narrow(reg_prop(set, dd, SPDRP_FRIENDLYNAME));
    if (d.name.empty()) d.name = narrow(reg_prop(set, dd, SPDRP_DEVICEDESC));
    d.port = port_chain(narrow(reg_prop(set, dd, SPDRP_LOCATION_PATHS)));
    // its driver's INF ("oem12.inf", "netrtwlanu.inf"; the driver key, readable without administrator rights)
    if (HKEY k = SetupDiOpenDevRegKey(set, &dd, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_READ); k != INVALID_HANDLE_VALUE) {
      wchar_t inf[MAX_PATH] = {};
      DWORD size = sizeof inf - sizeof(wchar_t), type = 0;
      if (RegQueryValueExW(k, L"InfPath", nullptr, &type, reinterpret_cast<BYTE *>(inf), &size) == ERROR_SUCCESS && type == REG_SZ)
        d.inf = narrow(inf);
      RegCloseKey(k);
    }
    d.package = is_package_file(widen(d.inf), d.vid, d.pid);
    ULONG st = 0, prob = 0;
    const CONFIGRET cr = CM_Get_DevNode_Status(&st, &prob, dd.DevInst, 0);
    d.present = cr == CR_SUCCESS;
    d.problem = d.present && (st & DN_HAS_PROBLEM) ? prob : 0;
    d.serial_less = serial_less(d.instance);
    d.locked = lock.has(hardware_id(d.vid, d.pid));
    d.state = classify(d.service, d.problem, d.locked);
    out.push_back(std::move(d));
  }
  SetupDiDestroyDeviceInfoList(set);
  return out;
}

std::string json_body(const std::vector<Device> &devs, const Lock &lock) {
  std::string j = "\"adapters\":[";
  for (size_t i = 0; i < devs.size(); i++) {
    const auto &d = devs[i];
    const Adapter *a = find_adapter(d.vid, d.pid);
    j += std::string(i ? "," : "") + "{\"instance\":" + json_str(d.instance) + ",\"vendorId\":" + std::to_string(d.vid) +
         ",\"productId\":" + std::to_string(d.pid) + ",\"model\":" + json_str(a ? a->name : "") +
         ",\"name\":" + json_str(d.name) + ",\"service\":" + json_str(d.service) + ",\"inf\":" + json_str(d.inf) +
         ",\"package\":" + (d.package ? "true" : "false") + ",\"problem\":" +
         std::to_string(d.problem) + ",\"port\":" + json_str(d.port) + ",\"present\":" + (d.present ? "true" : "false") +
         ",\"serialLess\":" + (d.serial_less ? "true" : "false") + ",\"locked\":" + (d.locked ? "true" : "false") +
         ",\"state\":\"" + state_name(d.state) + "\"}";
  }
  j += "],\"lock\":{\"on\":" + std::string(lock.on ? "true" : "false") +
       ",\"retroactive\":" + (lock.retroactive ? "true" : "false") + ",\"ours\":[";
  for (size_t i = 0; i < lock.ours.size(); i++) j += (i ? "," : "") + json_str(lock.ours[i]);
  // ours recorded but gone from the list: something else (a domain's Group Policy) rewrote it
  bool lost = false;
  for (const auto &id : lock.ours) lost |= !lock.has(id);
  return j + "],\"lost\":" + (lost ? "true" : "false") + "}";
}

}  // namespace kp::windrv
#endif
