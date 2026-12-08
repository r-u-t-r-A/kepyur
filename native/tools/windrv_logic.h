// The Windows driver setup's pure parts (no Windows headers, so ctest checks them on Linux too): kepyur's adapters,
// their USB hardware IDs, the WinUSB driver package Kepyur-driver.exe makes for one of them, the old device
// installation lock's list (only taken off now), and an adapter's driver state.
//
// The package: an INF for exactly one adapter's ID that installs Windows' own WinUSB (Include/Needs winusb.inf, as
// Microsoft's "custom INF for WinUSB" does) with FeatureScore 0, so Windows ranks it above the Realtek Wi-Fi driver
// (netrtwlanu.inf, built into Windows 11, which matches the same ID). With the best-ranked driver installed, Windows
// has nothing to swap in on a replug, a reboot or from Windows Update; a new port gets it too, without a prompt.
// Picking inbox winusb.inf by hand (it matches none of the adapter's IDs) lost that ranking on every replug, and the
// lock (HKLM\SOFTWARE\Policies\Microsoft\Windows\DeviceInstall\Restrictions\DenyDeviceIDs) that blocked the swap
// left the adapter on "reinstall the driver" (Code 18) instead, and blocked Zadig too: install and undo remove it.
#pragma once
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace kp::windrv {

struct Adapter {
  uint16_t vid, pid;
  const char *name;
};
// web/app/src/lib/app.svelte.js ADAPTERS; 0bda:b812 is Realtek's own ID (Cudy WU1400, generic adapters)
inline constexpr Adapter kAdapters[] = {
    {0x2357, 0x0115, "TP-Link Archer T4U v3"},
    {0x2357, 0x012d, "TP-Link Archer T3U"},
    {0x2357, 0x0138, "TP-Link Archer T3U Plus"},
    {0x0bda, 0xb812, "Cudy WU1400 / RTL8812BU"},
};

inline const Adapter *find_adapter(uint16_t vid, uint16_t pid) {
  for (const auto &a : kAdapters)
    if (a.vid == vid && a.pid == pid) return &a;
  return nullptr;
}
inline bool ours(uint16_t vid, uint16_t pid) { return find_adapter(vid, pid) != nullptr; }

inline std::string upper(std::string s) {
  for (auto &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}
inline bool iequal(const std::string &a, const std::string &b) { return upper(a) == upper(b); }

/** "USB\VID_2357&PID_0138": the hardware ID the lock lists (it matches every revision and every port). */
inline std::string hardware_id(uint16_t vid, uint16_t pid) {
  char b[32];
  std::snprintf(b, sizeof b, "USB\\VID_%04X&PID_%04X", vid, pid);
  return b;
}

/** The VID and PID in a device instance ID or hardware ID ("USB\VID_2357&PID_0138\..."), any case. */
inline bool parse_vid_pid(const std::string &id, uint16_t &vid, uint16_t &pid) {
  const std::string u = upper(id);
  if (u.rfind("USB\\", 0) != 0) return false;
  const auto v = u.find("VID_"), p = u.find("PID_");
  if (v == std::string::npos || p == std::string::npos || v + 8 > u.size() || p + 8 > u.size()) return false;
  try {
    size_t n1 = 0, n2 = 0;
    const unsigned long a = std::stoul(u.substr(v + 4, 4), &n1, 16), b = std::stoul(u.substr(p + 4, 4), &n2, 16);
    if (n1 != 4 || n2 != 4) return false;
    vid = static_cast<uint16_t>(a);
    pid = static_cast<uint16_t>(b);
    return true;
  } catch (...) {
    return false;
  }
}

/** An instance ID without a USB serial number ends in a location ("5&1A2B3C4D&0&2"): every port is a new device. */
inline bool serial_less(const std::string &instance) {
  const auto s = instance.rfind('\\');
  return s != std::string::npos && instance.find('&', s) != std::string::npos;
}

/** The USB port chain in a location path ("PCIROOT(0)#PCI(1400)#USBROOT(0)#USB(2)#USB(1)" -> "2.1"), as libusb's
 *  libusb_get_port_numbers gives it; "" if there is none. */
inline std::string port_chain(const std::string &location_path) {
  std::string out;
  size_t i = 0;
  while ((i = location_path.find("#USB(", i)) != std::string::npos) {
    i += 5;
    const auto e = location_path.find(')', i);
    if (e == std::string::npos) break;
    out += (out.empty() ? "" : ".") + location_path.substr(i, e - i);
    i = e;
  }
  return out;
}

// ---- the WinUSB driver package (one per adapter ID) ----

/** "kepyur_0bda_b812": the package's INF and catalog name. */
inline std::string package_name(uint16_t vid, uint16_t pid) {
  char b[32];
  std::snprintf(b, sizeof b, "kepyur_%04x_%04x", vid, pid);
  return b;
}

/** The INF's first line: how Kepyur-driver finds its own package among Windows' oemNN.inf copies. */
inline std::string package_marker(uint16_t vid, uint16_t pid) { return "; kepyur-winusb " + hardware_id(vid, pid); }

/** Whether an INF's text is kepyur's package for vid:pid. */
inline bool is_package(const std::string &inf_text, uint16_t vid, uint16_t pid) {
  return upper(inf_text).find(upper(package_marker(vid, pid))) != std::string::npos;
}

/** The INF. date: "MM/DD/YYYY" (DriverVer); guid: WinUSB's DeviceInterfaceGUIDs ("{...}") that libusb opens. */
inline std::string package_inf(uint16_t vid, uint16_t pid, const std::string &model, const std::string &date,
                               const std::string &guid) {
  const std::string name = package_name(vid, pid), id = hardware_id(vid, pid);
  std::string models;
  for (const char *arch : {"NTamd64", "NTarm64", "NTx86"})
    models += std::string("\r\n[Kepyur.") + arch + "]\r\n%Device% = Kepyur_Install, " + id + "\r\n";
  return package_marker(vid, pid) +
         "\r\n; WinUSB for " + model + ", made on this PC by Kepyur-driver.exe (Kepyur's driver setup). Undo there removes it.\r\n"
         "\r\n[Version]\r\n"
         "Signature   = \"$Windows NT$\"\r\n"
         "Class       = USBDevice\r\n"
         "ClassGuid   = {88BAE032-5A81-49F0-BC3D-A4FF138216D6}\r\n"
         "Provider    = %Provider%\r\n"
         "CatalogFile = " + name + ".cat\r\n"
         "DriverVer   = " + date + ",1.0.0.0\r\n"
         "PnpLockdown = 1\r\n"
         "\r\n[Manufacturer]\r\n%Provider% = Kepyur, NTamd64, NTarm64, NTx86\r\n" +
         models +
         "\r\n; Windows' own WinUSB; FeatureScore 0 ranks it above the Wi-Fi driver for the same ID\r\n"
         "[Kepyur_Install]\r\nInclude = winusb.inf\r\nNeeds = WINUSB.NT\r\nFeatureScore = 0x00\r\n"
         "\r\n[Kepyur_Install.Services]\r\nInclude = winusb.inf\r\nNeeds = WINUSB.NT.Services\r\n"
         "\r\n[Kepyur_Install.HW]\r\nAddReg = Kepyur_AddReg\r\n"
         "\r\n[Kepyur_AddReg]\r\nHKR,,DeviceInterfaceGUIDs,0x10000,\"" + guid + "\"\r\n"
         "\r\n[Strings]\r\nProvider = \"Kepyur\"\r\nDevice = \"" + model + " (Kepyur, WinUSB)\"\r\n";
}

/** The catalog definition (makecat's .cdf) for the package's INF in dir (a Windows path, no trailing \\). */
inline std::string package_cdf(const std::string &dir, uint16_t vid, uint16_t pid) {
  const std::string name = package_name(vid, pid), os = "0x10010001:OSAttr:2:6.1,2:6.2,2:6.3,2:10.0";
  return "[CatalogHeader]\r\nName=" + name + ".cat\r\nResultDir=" + dir +
         "\r\nPublicVersion=0x0000001\r\nEncodingType=0x00010001\r\nCATATTR1=" + os +
         "\r\n\r\n[CatalogFiles]\r\n<hash>" + name + ".inf=" + dir + "\\" + name + ".inf\r\n<hash>" + name +
         ".infATTR1=0x10010001:File:" + name + ".inf\r\n<hash>" + name + ".infATTR2=" + os + "\r\n";
}

// ---- the lock's list: value name -> ID ----
using Entries = std::vector<std::pair<std::string, std::string>>;

inline bool listed(const Entries &e, const std::string &id) {
  for (const auto &[n, v] : e)
    if (iequal(v, id)) return true;
  return false;
}

/** The value names to delete: the entries listing one of ids (only kepyur's own: the caller passes those). */
inline std::vector<std::string> lock_removals(const Entries &existing, const std::vector<std::string> &ids) {
  std::vector<std::string> del;
  for (const auto &[n, v] : existing)
    for (const auto &id : ids)
      if (iequal(v, id)) {
        del.push_back(n);
        break;
      }
  return del;
}

// ---- an adapter's driver ----
enum class State { WinUsb, Wifi, None, Blocked, Error };

inline const char *state_name(State s) {
  switch (s) {
    case State::WinUsb: return "winusb";
    case State::Wifi: return "wifi";
    case State::None: return "none";
    case State::Blocked: return "blocked";
    default: return "error";
  }
}

/** service: the device's driver service ("WinUSB", "rtwlanu", "" for none); problem: its Device Manager problem code
 *  (0: none); locked: its ID is in the lock. No driver while locked is the lock's doing (a new port): Repair.
 *  WinUSB with a problem (Code 18 "reinstall": Windows wanted another driver and was refused) is an error. */
inline State classify(const std::string &service, uint32_t problem, bool locked) {
  if (iequal(service, "WinUSB")) return problem == 0 ? State::WinUsb : State::Error;
  if (!service.empty() && problem == 0) return State::Wifi;
  if (service.empty() || problem == 1 /*not configured*/ || problem == 28 /*no driver*/)
    return locked ? State::Blocked : State::None;
  return State::Error;
}

inline std::string json_str(const std::string &s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) < 0x20) {
      if (c == '\n') o += "\\n";
      continue;
    }
    o += c;
  }
  return o + "\"";
}

}  // namespace kp::windrv
