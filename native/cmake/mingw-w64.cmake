# Cross-compiling the desktop app for Windows (x86-64) with MinGW-w64 GCC on Linux: scripts/build-windows.sh.
# Fedora: sudo dnf install mingw64-gcc-c++ mingw64-libusb1 mingw64-winpthreads-static
# (Debian/Ubuntu: g++-mingw-w64-x86-64-posix and a libusb built for it; set MINGW_SYSROOT to where it is.)
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(MINGW_TRIPLE x86_64-w64-mingw32 CACHE STRING "the cross compiler's prefix")
set(MINGW_SYSROOT /usr/${MINGW_TRIPLE}/sys-root/mingw CACHE PATH "the Windows libraries' root (libusb-1.0 in it)")
set(CMAKE_C_COMPILER ${MINGW_TRIPLE}-gcc)
set(CMAKE_CXX_COMPILER ${MINGW_TRIPLE}-g++)
set(CMAKE_RC_COMPILER ${MINGW_TRIPLE}-windres)
set(CMAKE_FIND_ROOT_PATH ${MINGW_SYSROOT})
# programs are the build machine's (mipsel binutils, xxd, python); libraries and headers the target's
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# pkg-config (devourer finds libusb with it) looks at the target's .pc files only
set(ENV{PKG_CONFIG_LIBDIR} ${MINGW_SYSROOT}/lib/pkgconfig)
set(ENV{PKG_CONFIG_PATH} "")
# the C++ runtime inside the .exe: fewer DLLs to ship (winpthread and libusb come along as DLLs)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libgcc -static-libstdc++")
