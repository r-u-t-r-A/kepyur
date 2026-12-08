// The Windows driver setup's pure parts (tools/windrv_logic.h), on any system: IDs, ports, the lock's list and an
// adapter's driver state.
#undef NDEBUG  // the checks are asserts: keep them in release builds
#include <cassert>
#include <cstdio>

#include "tools/windrv_logic.h"

using namespace kp::windrv;

int main() {
  // our adapters, and nothing else
  assert(ours(0x2357, 0x0138) && ours(0x2357, 0x0115) && ours(0x2357, 0x012d) && ours(0x0bda, 0xb812));
  assert(!ours(0x0bda, 0x8812) && !ours(0x0bda, 0xa81a) && !ours(0x2357, 0x0139));

  assert(hardware_id(0x2357, 0x0138) == "USB\\VID_2357&PID_0138");
  assert(hardware_id(0x0bda, 0xb812) == "USB\\VID_0BDA&PID_B812");

  uint16_t v = 0, p = 0;
  assert(parse_vid_pid("USB\\VID_2357&PID_0138\\00E04C000001", v, p) && v == 0x2357 && p == 0x0138);
  assert(parse_vid_pid("usb\\vid_0bda&pid_b812&rev_0210", v, p) && v == 0x0bda && p == 0xb812);
  assert(!parse_vid_pid("PCI\\VEN_8086&DEV_A0F0", v, p));
  assert(!parse_vid_pid("USB\\ROOT_HUB30\\4&1", v, p));
  assert(!parse_vid_pid("USB\\VID_23", v, p));

  assert(!serial_less("USB\\VID_2357&PID_0138\\00E04C000001"));
  assert(serial_less("USB\\VID_2357&PID_0138\\5&1A2B3C4D&0&2"));

  assert(port_chain("PCIROOT(0)#PCI(1400)#USBROOT(0)#USB(2)#USB(1)") == "2.1");
  assert(port_chain("PCIROOT(0)#PCI(0D00)#USBROOT(0)#USB(3)") == "3");
  assert(port_chain("ACPI(_SB_)#ACPI(PCI0)") == "");

  // the old lock's list: only kepyur's own entries come off, never another program's
  const Entries existing = {{"1", "USB\\VID_1234&PID_5678"}, {"3", "usb\\vid_2357&pid_0115"}};
  assert(listed(existing, "USB\\VID_2357&PID_0115") && !listed(existing, "USB\\VID_0BDA&PID_B812"));
  // removals: only the IDs asked for, never another program's entry
  const auto del = lock_removals(existing, {"USB\\VID_2357&PID_0115"});
  assert(del.size() == 1 && del[0] == "3");
  assert(lock_removals(existing, {"USB\\VID_0BDA&PID_B812"}).empty());

  // the WinUSB package for the WU1400's ID
  assert(package_name(0x0bda, 0xb812) == "kepyur_0bda_b812");
  const std::string inf = package_inf(0x0bda, 0xb812, "Cudy WU1400 / RTL8812BU", "12/08/2026", "{6C3B8E2A-4F1D-4B8E-9A57-2D0F8C1E5B73}");
  assert(inf.rfind("; kepyur-winusb USB\\VID_0BDA&PID_B812\r\n", 0) == 0);  // the marker is the first line
  assert(is_package(inf, 0x0bda, 0xb812) && !is_package(inf, 0x2357, 0x0138));
  assert(is_package("; KEPYUR-WINUSB usb\\vid_0bda&pid_b812\r\n", 0x0bda, 0xb812));  // any case
  for (const char *must : {"CatalogFile = kepyur_0bda_b812.cat", "DriverVer   = 12/08/2026,1.0.0.0", "Class       = USBDevice",
                           "[Kepyur.NTamd64]\r\n%Device% = Kepyur_Install, USB\\VID_0BDA&PID_B812", "[Kepyur.NTarm64]",
                           "Include = winusb.inf\r\nNeeds = WINUSB.NT\r\nFeatureScore = 0x00",
                           "Needs = WINUSB.NT.Services", "HKR,,DeviceInterfaceGUIDs,0x10000,\"{6C3B8E2A-4F1D-4B8E-9A57-2D0F8C1E5B73}\"",
                           "Device = \"Cudy WU1400 / RTL8812BU (Kepyur, WinUSB)\""})
    assert(inf.find(must) != std::string::npos);
  assert(inf.find('\n') == inf.find("\r\n") + 1);  // CRLF lines
  const std::string cdf = package_cdf("C:\\ProgramData\\Kepyur\\driver", 0x0bda, 0xb812);
  for (const char *must : {"Name=kepyur_0bda_b812.cat", "ResultDir=C:\\ProgramData\\Kepyur\\driver\r\n",
                           "<hash>kepyur_0bda_b812.inf=C:\\ProgramData\\Kepyur\\driver\\kepyur_0bda_b812.inf\r\n",
                           "<hash>kepyur_0bda_b812.infATTR1=0x10010001:File:kepyur_0bda_b812.inf"})
    assert(cdf.find(must) != std::string::npos);

  // an adapter's driver state
  assert(classify("WinUSB", 0, false) == State::WinUsb);
  assert(classify("winusb", 0, true) == State::WinUsb);
  assert(classify("WinUSB", 10, false) == State::Error);
  assert(classify("WinUSB", 18, true) == State::Error);  // Code 18 after a refused swap: set up again
  assert(classify("rtwlanu", 0, false) == State::Wifi);
  assert(classify("", 28, false) == State::None);
  assert(classify("", 28, true) == State::Blocked);  // a new port while the lock is on: Repair
  assert(classify("", 0, false) == State::None);
  assert(classify("rtwlanu", 10, false) == State::Error);
  assert(std::string(state_name(State::Blocked)) == "blocked");

  assert(json_str("a\"b\\c\nd") == "\"a\\\"b\\\\c\\nd\"");
  std::puts("windrv_logic: ok");
  return 0;
}
