/* libusb config.h for MinGW-w64 (Windows, WinUSB backend), written by hand: what libusb's configure produces for
 * --host=x86_64-w64-mingw32 (configure.ac: platform windows). */
#define DEFAULT_VISIBILITY /**/
#define ENABLE_LOGGING 1
#define PLATFORM_WINDOWS 1
#define PRINTF_FORMAT(a, b) __attribute__((__format__(__printf__, a, b)))
#define HAVE_STRUCT_TIMESPEC 1
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
