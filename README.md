# Kobalt Installer

Install a published [Kobalt](https://github.com/nicoverbruggen/kobalt) release on a Kobo over USB. The installer finds connected Kobo drives, or you can choose the drive folder manually. It shows the installed version and the most recently published stable or prerelease package for that Kobo, including releases that predate OTA updates. Drafts and nightly builds are excluded. You can also remove Kobalt and keep your reading data and settings. Safely eject the device to apply the change.

Build with CMake 3.22+, Ninja, a native compiler, and Qt 6.11+ with Widgets and Network. If needed, pass `-DCMAKE_PREFIX_PATH=/path/to/qt` when configuring. Build and test from this repository’s root.

| Host | Build and package |
| --- | --- |
| Linux | Configure with `cmake --preset linux -DKOBALT_APPIMAGETOOL=/path/to/appimagetool -DKOBALT_APPIMAGE_RUNTIME=/path/to/runtime`, then run `cmake --build --preset appimage`. Use AppImage tools that match the Linux architecture. |
| macOS | Run `cmake --preset mac`, `cmake --build --preset mac`, and `cmake --install build/installer-mac --prefix build/installer-mac/package`. This creates an ad-hoc-signed universal app. |
| Windows | From the Visual Studio x64 developer prompt with NSIS installed, run `cmake --preset windows` and `cmake --build --preset windows-exe`. The portable executable is in `build/installer-windows/`. |

Run `cmake --build --preset <host>` and `ctest --preset <host>` to test package handling on fake drives and check startup headlessly. The installer repository builds independently of the Kobalt reader repository.

GitHub Actions builds and smoke-tests five packages on pushes, pull requests, and manual runs. Download the Windows x64 or ARM64 portable executable, the Linux amd64 or ARM64 AppImage, or the zipped macOS ARM64 app from the run's artifacts. Pushing an installer version tag such as `v1.0.0` publishes those packages and their checksums on the installer’s GitHub release. Tags ending in `-alpha.N`, `-beta.N`, or `-rc.N` publish prereleases. On Linux, mark the downloaded AppImage executable before launching it.
