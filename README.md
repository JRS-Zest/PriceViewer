# PriceViewer_cpp (source package for GitHub)

This folder is a minimized source package extracted for GitHub upload.

## Included

- `CMakeLists.txt`
- `categories.json`
- `include/`
- `res/`
- `src/`

## Build requirements

- Windows
- Visual Studio 2022 Build Tools (MSVC v143)
- CMake 3.15+

## Build

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
```

Executable output:

- `build/bin/Release/露店価格Viewer.exe`
