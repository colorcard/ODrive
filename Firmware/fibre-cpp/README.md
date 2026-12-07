# fibre-cpp

Embedded C++ implementation of the Fibre protocol used by the ODrive firmware.

This repository now builds fibre-cpp directly from source through the CMake
firmware build (`Firmware/CMakeLists.txt` and `Firmware/cmake/firmware-sources.cmake`).
There is no Tup/package.lua or standalone libfibre build in this tree.

## Configuration defines

- `FIBRE_ENABLE_SERVER={0|1}`: expose local objects to remote peers.
- `FIBRE_ENABLE_CLIENT={0|1}`: discover and access remote objects.
- `FIBRE_ENABLE_EVENT_LOOP={0|1}`: built-in event loop (not available on all platforms).
- `FIBRE_ALLOW_HEAP={0|1}`: allow heap allocation.
- `FIBRE_MAX_LOG_VERBOSITY={0...5}`: maximum compiled-in log level.
- `FIBRE_DEFAULT_LOG_VERBOSITY={0...5}`: default runtime log level.

The firmware build sets the embedded-safe values in `Firmware/CMakeLists.txt`.

## Using

Include `fibre/...` headers from `include/`. The ODrive firmware is the primary
reference application.
