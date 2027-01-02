# Vendored OpenH264 2.6.0

Source (project): https://github.com/cisco/openh264
Release: v2.6.0 (2.6.0)
Upstream license: BSD 2-Clause (see `LICENSE` in this directory).

Files vendored here:
- `include/wels/*.h` - OpenH264 API headers from the v2.6.0 source release (BSD-2-Clause).
- `linux64/libopenh264.a` - Linux x86_64 static library built from OpenH264 v2.6.0 source (BSD-2-Clause), linked statically.
- `win64/libopenh264.a` - Windows x86_64 static library built from OpenH264 v2.6.0 source with mingw-w64 (BSD-2-Clause), linked statically.

Notes:
- OpenH264 is used as the H.264 encoder backend for the vendored FFmpeg build
  (`--enable-libopenh264`), keeping FFmpeg under LGPL v2.1+ (no GPL/x264).
- Both Linux and Windows link OpenH264 statically (no OpenH264 DLL/.so runtime dependency).
- When distributing, include the OpenH264 BSD license notice (`LICENSE`).
