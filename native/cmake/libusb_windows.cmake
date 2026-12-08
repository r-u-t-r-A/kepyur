# libusb for Windows, built from third_party/libusb (v1.0.29) as a static library instead of MinGW's DLL, plus a
# pkg-config file so devourer's pkg_check_modules(libusb-1.0) finds its headers (as cmake/libusb_android.cmake).
#
# One change, made here on a copy (the submodule is not edited): libusb never sets WinUSB's RAW_IO pipe policy, and
# without it WinUSB hands queued bulk-IN reads to the host controller one at a time. The adapter streams 160 MB/s
# in 16 kB reads (~10,000 a second), and the gaps between them lost data on Windows (2026-12-08). The copy turns
# RAW_IO on for the IN endpoints listed in the environment variable KEPYUR_RAW_IO (hex, e.g. "84"; kp_desktop sets
# it when it is not set; "0" turns it off, to compare). RAW_IO needs reads of whole max-packet multiples: the stream's 16 kB reads are.
set(_lu ${KEPYUR_ROOT}/third_party/libusb)
if(NOT EXISTS ${_lu}/libusb/core.c)
  message(FATAL_ERROR "third_party/libusb is not checked out: git submodule update --init third_party/libusb")
endif()
set(_src_in ${_lu}/libusb/os/windows_winusb.c)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_src_in})
file(READ ${_src_in} _src)
set(_fn_anchor "static int winusbx_configure_endpoints(int sub_api, struct libusb_device_handle *dev_handle, uint8_t iface)\n{")
set(_fn "/* kepyur: whether KEPYUR_RAW_IO (hex endpoint addresses, e.g. \"84\" or \"84 86\") lists ep */
static bool kepyur_raw_io(uint8_t ep)
{
	const char *s = getenv(\"KEPYUR_RAW_IO\");
	char *end;
	while (s && *s) {
		unsigned long v = strtoul(s, &end, 16);
		if (end == s) { s++; continue; }
		if (v == ep) return true;
		s = end;
	}
	return false;
}

")
set(_raw_anchor "\t\tif (sub_api == SUB_API_LIBUSBK) {\n\t\t\tif (!WinUSBX[sub_api].SetPipePolicy(winusb_handle, endpoint_address,\n\t\t\t\tISO_ALWAYS_START_ASAP")
set(_raw "\t\t/* kepyur: RAW_IO (see native/cmake/libusb_windows.cmake) */
\t\tif ((endpoint_address & LIBUSB_ENDPOINT_IN) && sub_api == SUB_API_WINUSB && kepyur_raw_io(endpoint_address)) {
\t\t\tpolicy = true;
\t\t\tif (!WinUSBX[sub_api].SetPipePolicy(winusb_handle, endpoint_address,
\t\t\t\tRAW_IO, sizeof(UCHAR), &policy))
\t\t\t\tusbi_warn(HANDLE_CTX(dev_handle), \"failed to enable RAW_IO for endpoint %02X\", endpoint_address);
\t\t\telse
\t\t\t\tusbi_dbg(HANDLE_CTX(dev_handle), \"RAW_IO on for endpoint %02X\", endpoint_address);
\t\t}

")
foreach(a _fn_anchor _raw_anchor)
  string(FIND "${_src}" "${${a}}" _at)
  if(_at LESS 0)
    message(FATAL_ERROR "libusb_windows.cmake: ${a} not found in ${_src_in} (libusb changed: update the patch)")
  endif()
endforeach()
string(REPLACE "${_fn_anchor}" "${_fn}${_fn_anchor}" _src "${_src}")
string(REPLACE "${_raw_anchor}" "${_raw}${_raw_anchor}" _src "${_src}")
set(_gen ${CMAKE_BINARY_DIR}/libusb_windows)
file(MAKE_DIRECTORY ${_gen})
file(WRITE ${_gen}/windows_winusb.c.new "${_src}")
file(COPY_FILE ${_gen}/windows_winusb.c.new ${_gen}/windows_winusb.c ONLY_IF_DIFFERENT)

add_library(usb-1.0-static STATIC
  ${_lu}/libusb/core.c ${_lu}/libusb/descriptor.c ${_lu}/libusb/hotplug.c ${_lu}/libusb/io.c
  ${_lu}/libusb/strerror.c ${_lu}/libusb/sync.c
  ${_lu}/libusb/os/events_windows.c ${_lu}/libusb/os/threads_windows.c ${_lu}/libusb/os/windows_common.c
  ${_lu}/libusb/os/windows_usbdk.c ${_gen}/windows_winusb.c)
target_include_directories(usb-1.0-static PRIVATE ${CMAKE_CURRENT_LIST_DIR}/libusb_windows ${_lu}/libusb/os)
target_include_directories(usb-1.0-static PUBLIC ${_lu}/libusb)
target_compile_options(usb-1.0-static PRIVATE -w)

set(_pcdir ${CMAKE_BINARY_DIR}/pkgconfig)
file(MAKE_DIRECTORY ${_pcdir})
file(WRITE ${_pcdir}/libusb-1.0.pc
"Name: libusb-1.0\nDescription: libusb (kepyur, built in-tree for Windows)\nVersion: 1.0.29\nLibs:\nCflags: -I${_lu}/libusb\n")
set(ENV{PKG_CONFIG_LIBDIR} ${_pcdir})
set(ENV{PKG_CONFIG_PATH} ${_pcdir})
set(ENV{PKG_CONFIG_SYSROOT_DIR} "")
