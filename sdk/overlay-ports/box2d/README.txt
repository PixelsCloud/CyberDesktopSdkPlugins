Box2D 3.2.0 vcpkg overlay

The port recipe, package manifest and libm.diff are based on the official
microsoft/vcpkg ports/box2d files retrieved on 2026-11-17:
https://github.com/microsoft/vcpkg/tree/master/ports/box2d
Their MIT notice is retained in VCPKG-LICENSE.txt.

Local recipe changes explicitly keep single precision and SIMD enabled.
The upstream v3.2.0 source archive is fixed by the SHA-512 in portfile.cmake.
libm.diff only adjusts non-Windows linkage; no simulation algorithm is patched.
The Box2D runtime's own MIT license is installed from its upstream LICENSE.
