// Windows only: kepyur's adapters as Windows sees them (their driver, its INF, problem code, port) and the old
// device installation lock (windrv_logic.h; Kepyur-driver only takes it off now). Reading needs no administrator rights: Kepyur.exe shows it, the elevated
// Kepyur-driver.exe (kp_driver.cpp) changes it.
#pragma once
#ifdef _WIN32
#include <string>
#include <vector>

#include "windrv_logic.h"

namespace kp::windrv {

struct Device {
  std::string instance;  // "USB\VID_2357&PID_0138\00E04C000001"
  std::string name;      // Device Manager's name for it
  std::string service;   // its driver's service: "WinUSB", "rtwlanu", "" (none)
  std::string inf;       // its driver's INF in %windir%\\INF: "oem12.inf", "netrtwlanu.inf", "winusb.inf"; "" (none)
  bool package = false;  // that INF is kepyur's WinUSB package for its ID (windrv_logic.h): Windows keeps it
  std::string port;      // the USB port chain, as libusb_get_port_numbers ("2.1"); "" if unknown
  uint16_t vid = 0, pid = 0;
  uint32_t problem = 0;  // Device Manager's problem code, 0: none
  bool present = true;
  bool serial_less = false;
  bool locked = false;  // its ID is in the lock (anyone's entry)
  State state = State::None;
};

struct Lock {
  bool on = false;           // DenyDeviceIDs = 1
  bool retroactive = false;  // DenyDeviceIDsRetroactive = 1: would uninstall WinUSB too
  Entries entries;           // the whole list (other software's or an administrator's entries too)
  std::vector<std::string> ours;  // the IDs kepyur added (HKLM\SOFTWARE\Kepyur\DriverLock)
  bool set_flag = false;          // kepyur turned DenyDeviceIDs on (Undo turns it off when the list is empty)
  bool has(const std::string &id) const { return on && listed(entries, id); }
};

inline constexpr wchar_t kRestrictionsKey[] = L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeviceInstall\\Restrictions";
inline constexpr wchar_t kDenyListKey[] = L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeviceInstall\\Restrictions\\DenyDeviceIDs";
inline constexpr wchar_t kOursKey[] = L"SOFTWARE\\Kepyur\\DriverLock";
// WinUSB's device interface for kepyur's adapters (the INF's DeviceInterfaceGUIDs; libusb opens the device by it)
inline constexpr wchar_t kInterfaceGuid[] = L"{6C3B8E2A-4F1D-4B8E-9A57-2D0F8C1E5B73}";

std::string narrow(const std::wstring &w);
std::wstring windows_dir();
/** Whether %windir%\\INF\\<inf> ("oem12.inf") is kepyur's package for vid:pid. */
bool is_package_file(const std::wstring &inf, uint16_t vid, uint16_t pid);
std::wstring widen(const std::string &s);

Lock read_lock();
/** kepyur's adapters: the ones plugged in, or (present_only false) every instance Windows remembers. */
std::vector<Device> adapters(const Lock &lock, bool present_only = true);
/** {"adapters":[...],"lock":{...}}' members, without the braces, for a status or a result. */
std::string json_body(const std::vector<Device> &devs, const Lock &lock);

}  // namespace kp::windrv
#endif
