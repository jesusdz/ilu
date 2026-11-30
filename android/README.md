# Android APKs with the commandline

## Install Java JDK 17

Download Java Development Kit 17 (JDK) from one of these pages:

- **Windows / Linux:** [OpenLogic OpenJDK downloads](https://www.openlogic.com/openjdk-downloads).
- **macOS:** [Eclipse Temurin (Adoptium)](https://adoptium.net/temurin/releases/?os=mac&arch=aarch64&package=jdk&version=17). OpenLogic only provides x86-64 builds for macOS, so use Temurin's `aarch64` build on Apple Silicon. Get the `.tar.gz` archive (not the `.pkg` installer) so it can be unzipped anywhere, like on the other platforms.

**NOTE:** It's important to have version 17. I could not complete the APK build process with other (older and newer) versions.

Unzip java in a directory of your preference.

The build scripts need to know where Java and the Android SDK are.
`environment.bat` / `environment.sh` read the `JAVA_HOME` and `ANDROID_HOME` environment variables;
if you don't want to define them globally, edit the default paths at the top of those scripts instead.
Adding `%JAVA_HOME%\bin` / `$JAVA_HOME/bin` to the `PATH` is not required. For example, on macOS / Linux in `~/.zshrc`:

```
export JAVA_HOME=~/Soft/jdk-17.0.21.1+2/Contents/Home
export ANDROID_HOME=~/Library/Android/sdk
```

**macOS notes:**

- The JDK uses the macOS bundle layout: `JAVA_HOME` is the `Contents/Home` subdirectory of the unzipped directory (note the **s** in `Contents`).
- If macOS refuses to run `java` because the archive was downloaded from the browser, remove the quarantine flag: `xattr -dr com.apple.quarantine <jdk-directory>`.

## Install Android SDK

### Bootstrap ANDROID_HOME

Download the [Android commandline tools](https://developer.android.com/studio) for your platform from the linked page (look for the "commandline tools" section).

Unzip the **Commandline tools** in a temporary directory (we will remove this directory later).

Open a command terminal and navigate to the temporary directory. Go to subdirectory `cmdline-tools\bin`:

```
# This is where we will install the Android SDK
set ANDROID_HOME=C:\Users\jesus\Soft\android-sdk

android --sdk=%ANDROID_HOME% sdk install cmdline-tools/latest
```

On macOS / Linux (`~/Library/Android/sdk` is the usual SDK location on macOS, also used by Android Studio):

```
export ANDROID_HOME=~/Library/Android/sdk

./android --sdk=$ANDROID_HOME sdk install cmdline-tools/latest
```

The bootstrap at `ANDROID_HOME` is ready. You can safely remove the temporary directory containing the commandline tools.

### Populate ANDROID_HOME

Open a command terminal and navigate to the `ANDROID_HOME` directory. Go to subdirectory `cmdline-tools\latest\bin`:

```
# The android tool finds the SDK through ANDROID_HOME (or pass --sdk=<path>)
set ANDROID_HOME=C:\Users\jesus\Soft\android-sdk

# Install build tools: aapt, aapt2, d8, zipalign, apksigner...
android sdk install build-tools/36.0.0

# Install platform tools: adb...
android sdk install platform-tools

# NDK and SDK development kits
android sdk install ndk/30.0.16248370
android sdk install platforms/android-36

# Check what is installed / available
android sdk list
android sdk list --all "ndk*"
```

On macOS / Linux the commands are the same, using `export ANDROID_HOME=...` instead of `set` and running the tool as `./android` from `cmdline-tools/latest/bin` (or adding that directory to the `PATH`).

`android sdk` replaces the older `sdkmanager` tool, which is still shipped in `cmdline-tools\latest\bin`. Package names use `/` instead of the `;` used by `sdkmanager` (`build-tools/36.0.0` vs `"build-tools;36.0.0"`).

These are the package versions the build was last tested with:

| Package                | Version        |
|------------------------|----------------|
| `build-tools`          | 36.0.0         |
| `cmdline-tools/latest` | 23.0.0         |
| `ndk`                  | 30.0.16248370  |
| `platform-tools`       | 37.0.3         |
| `platforms/android-36` | 2.0.0          |

The build scripts don't detect these versions. If you install different ones, update the paths in `environment.bat` and `environment.sh` (`ANDROID_PLATFORM_DIR`, `NDK`, `BUILD_TOOLS`).

`environment.sh` picks the NDK prebuilt toolchain from the host it runs on (`darwin-x86_64` on macOS, `linux-x86_64` on Linux). On Apple Silicon the NDK directory is still called `darwin-x86_64`, but its binaries are universal and run natively.

**NOTE 1:** The **build-tools** version must be at least as new as the **platform** (`android.jar`) version. Older `aapt`/`aapt2` cannot parse the resource table of newer `android.jar` files and spam alignment / out of bounds errors.

**NOTE 2:** Older versions of the **build-tools** had an issue in their **d8** script, which was passing the deprecated argument `-Djava.ext.dirs` to java (only accepted by previous versions of the JDK). This is fixed in recent versions.

**NOTE 3:** Once the commandline tools are installed inside `ANDROID_HOME`, `android` finds the SDK through the `ANDROID_HOME` variable, so `--sdk` is only needed for the bootstrap step.

Close the command line. We have everything we need to compile and deploy the Android app.


## Build and install

The `install` step pushes `build/shaders.dat` and `build/assets.dat` from the repository root to the device, and the `aab` step bundles them into the AAB (the app copies them to internal storage at startup), so build them first with the desktop build (`make.bat data` on Windows, `make data` on macOS / Linux). See the main [README](../README.md).

From the `android` directory:

```
build.bat              # compile the native libraries (libgame.so, libengine.so)
build.bat apk          # package, align and sign bin\NativeActivity.apk
build.bat install      # install the APK and push shaders.dat / assets.dat to the device
build.bat aab          # build and sign bin\NativeActivity.aab (App Bundle for Google Play), bundling the .dat files
build.bat install-aab  # install from the AAB (APKs generated for the connected device)
build.bat keystore     # create ilu.aab.keystore, the upload key that signs the AAB (once)
```

On macOS / Linux, use `build.sh` with the same targets:

```
./build.sh              # compile the native libraries (libgame.so, libengine.so)
./build.sh apk          # package, align and sign bin/NativeActivity.apk
./build.sh install      # install the APK and push shaders.dat / assets.dat to the device
./build.sh aab          # build and sign bin/NativeActivity.aab (App Bundle for Google Play), bundling the .dat files
./build.sh install-aab  # install from the AAB (APKs generated for the connected device)
./build.sh keystore     # create ilu.aab.keystore, the upload key that signs the AAB (once)
./run.sh                # launch the app on the device and show its log
```

The application ID (`dev.ilustudio.test`) is set by `PACKAGE_NAME` in `environment.bat` / `environment.sh`. The Java package of `MainActivity` is declared separately in `src/dev/ilustudio/test/MainActivity.java` and in `AndroidManifest.xml`.

### App Bundle (AAB) for Google Play

Google Play only accepts Android App Bundles. The `apk` / `install` targets stay the normal way to develop and sideload; use `aab` to make the bundle you upload to Play, and `install-aab` to check on a device that the bundle works. `aab` packs the native libraries, so run the default target first.

The AAB targets need [bundletool](https://github.com/google/bundletool/releases), which is not part of the Android SDK. Download `bundletool-all-<version>.jar` and save it as `$ANDROID_HOME/bundletool/bundletool.jar` (`%ANDROID_HOME%\bundletool\bundletool.jar` on Windows), or point the `BUNDLETOOL_JAR` environment variable to it.

Signing the AAB prints `The signer's certificate is self-signed`. This warning from `jarsigner` is expected: Android signing keys are self-signed.

Before uploading a bundle to Play:

- Increase `android:versionCode` for every upload.

#### Signing keys

The scripts use two keystores in the `android` directory, both ignored by git and left alone by `clean` / `cleanall`:

- `ilu.apk.keystore` signs the APKs (`apk`, and the device APKs generated by `install-aab`). It is a throwaway development key with its password in the scripts, created automatically when missing.
- `ilu.aab.keystore` is the upload key that signs the AAB for Google Play (Play App Signing then re-signs the APKs it delivers). `aab` fails if it is missing, and only the `keystore` target creates it:

```
build.bat keystore     # Windows
./build.sh keystore     # macOS / Linux
```

`keytool` prompts for the password. `jarsigner` prompts for the password again every time `aab` signs, so it never ends up in a script or in the shell history. `keystore` refuses to overwrite an existing `ilu.aab.keystore`.

Back up `ilu.aab.keystore` and its password outside the repository: every upload must be signed with the same key, and losing it means asking Google for an upload key reset. To build on another machine, copy the backup into the `android` directory.


## Prepare your phone for debugging

### Enable debugging

- Make sure to have USB debugging enabled on your phone:
  - [Unlock the developer options](https://developer.android.com/studio/debug/dev-options).
- Enable the option *USB debugging*
- Enable the option *Wireless debugging* (for debugging over wireless connections)

### Play Protect

Recent Android versions may block the install with `INSTALL_FAILED_VERIFICATION_FAILURE` and a message saying the app was built for an older Android version. Keep `targetSdkVersion` in `AndroidManifest.xml` up to date (currently 36). If installs over USB are still blocked, disable *Verify apps over USB* in the developer options.

### Renderdoc captures

On some devices, the global `VK_LAYER_RENDERDOC_Capture` layer doesn't seem to be visible by Vulkan and it returns a `VK_ERROR_LAYER_NOT_PRESENT` when calling `vkCreateInstance`.

To fix this, open the developer options on your phone and:
- Enable the option *Disable permission monitoring*.

### Other useful options

- Enable the option *Keep screen on while charging* or *Stay awake*

## Debugging an APK

- Make sure your APK is debuggable:
  - The `apk` target passes `--debug-mode` to `aapt` / `aapt2`, which adds `android:debuggable="true"` to the packaged manifest. `AndroidManifest.xml` itself leaves it out, so `aab` builds are not debuggable (Play rejects debuggable bundles).
- Make the APK and install it in your device.
- Again, in the developer options on your phone:
  - Press *Select debug app* and select your app here.
  - Enable the *Wait for debugger* option.

## Debugging commands

`${TOOLCHAIN}` and `${ADB}` below are the variables defined in `environment.sh`. The `lldb-server` path depends on the clang version shipped with the NDK (`clang/21` in NDK 30.0.16248370); find it with `find ${NDK} -name lldb-server -path '*aarch64*'`.

```
adb shell pm dump dev.ilustudio.test | grep versionCode

Server:
(pc) LLDB_SERVER_DIR=${TOOLCHAIN}/lib/clang/21/lib/linux/aarch64
(pc) pushd ${LLDB_SERVER_DIR}
(pc) ${ADB} push lldb-server /data/local/tmp
(pc) popd
(pc) adb shell
(device) cd /data/local/tmp
(device) ./lldb-server platform --listen "*:9999" --server

Client:
(pc) adb devices // Note down the name of the device
(pc) adb shell pidof dev.ilustudio.test // Note down the pid of the process
(pc) adb forward tcp:9999 tcp:9999
(pc) ${TOOLCHAIN}/bin/lldb.sh
(lldb) platform select remote-android
(lldb) platform connect connect://<device-name>:9999
(lldb) platform process attach --pid <pid-number> // fails with "Operation not permitted"
```

### Server terminal
```
./debug.sh
```

### Client terminal 1
```
${TOOLCHAIN}/bin/lldb.sh
(lldb) platform select remote-android
(lldb) platform connect unix-abstract-connect:///dev.ilustudio.test/debug.socket
(lldb) attach <pid>
```

### Client terminal 2
```
adb forward tcp:12345 jdwp:<pid>
jdb -attach localhost:12345
```

### Client terminal 1 (again)
```
(lldb) continue
// Then the application crashes
```

## Some reference links

* [Android NDK](https://developer.android.com/ndk/downloads)
* [Android SDK Platform tools](https://developer.android.com/studio/releases/platform-tools)
* [System.loadLibrary() couldn't find native library](https://stackoverflow.com/questions/27421134/system-loadlibrary-couldnt-find-native-library-in-my-case)
* [AAPT2](https://developer.android.com/studio/command-line/aapt2)
* [AAPT Issue](https://stackoverflow.com/questions/23522153/manually-aapt-add-native-library-so-to-apk)
* [Debugging C++ of an APK using lldb from the console](https://stackoverflow.com/questions/53448796/debugging-c-code-of-an-android-app-using-lldb-from-the-console)
* [lldb-server manual page](https://lldb.llvm.org/man/lldb-server.html)
* [lldb manual page](https://lldb.llvm.org/man/lldb.html)
* [Debugging Android Native with LLDB](https://www.lili.kim/2019/01/28/android/Debug%20Android%20Native%20with%20LLDB/)
* [Useful thread where the last question is key](https://stackoverflow.com/questions/53733781/how-do-i-use-lldb-to-debug-c-code-on-android-on-command-line)
