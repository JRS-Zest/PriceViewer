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

## Where to place it

This tool is designed to be used together with JRSChatCPP.
Place the `露店価格Viewer` folder next to the main JRSChatCPP folder, then put the executable and `categories.json` inside it.

Example:

```text
JRSChatCPP/
	JRSChatCPP.exe
	sounds/
	露店価格Viewer/
		露店価格Viewer.exe
		categories.json
```

Important points:

- The folder name should be `露店価格Viewer`.
- `categories.json` is expected in that folder.
- This app is a companion viewer, so it makes sense together with JRSChatCPP.
