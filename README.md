# Socket-Clipboard

LAN-wide plain-text clipboard synchronization for Windows, implemented in C++.

The application watches the Windows Unicode-text clipboard and sends changes to
the peers supplied on the command line. Each running instance also accepts
incoming clipboard updates on the same TCP port. It has no GUI and runs in the
foreground; press Ctrl+C to exit.

## Build

Build with CMake and a Windows C++17 compiler:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

Protocol tests can be built and run on Windows, macOS, or Linux:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The clipboard application itself is built only on Windows and requires no
third-party libraries.

## Run

```powershell
.\build\Release\SocketClipboard.exe --port 5000 --peer computer-a --peer 192.168.1.20
```

Run the program on each computer, listing the other computers as peers. Use the
same port on every instance and allow inbound TCP connections to that port in
the Windows firewall. Port 5000 is the default.

The C++ port currently synchronizes plain text only. Image and file transfer,
the original graphical interface, tray icon, and registry-based settings are
not included.

## Protocol

Packets use a versioned `SCLP` header followed by UTF-8 text. Incoming payloads
are limited to 16 MiB and validated before updating the clipboard. This is a
new protocol and is not wire-compatible with the former .NET BinaryFormatter
application; update all peers together.

## License

Distributed under the [MIT License](LICENSE).