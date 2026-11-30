setlocal
@echo off

REM ######################################################
REM Configure environment variables
REM ######################################################

call environment.bat

if %errorlevel% neq 0 (
	echo Environment not ready.
	exit /b 1
)




REM ######################################################
REM Target to build
REM ######################################################

set target=%1
if [%target%] == [] goto build
if "%target%" == "build" goto build
if "%target%" == "apk" goto apk
if "%target%" == "install" goto install
if "%target%" == "aab" goto aab
if "%target%" == "install-aab" goto install_aab
if "%target%" == "keystore" goto keystore
if "%target%" == "clean" goto clean
if "%target%" == "cleanall" goto cleanall

echo Invalid target
exit /b 0




REM ######################################################
REM Compile the C native library
REM ######################################################
: build

REM ------------------------------------------------------
REM Compile native Android code

rmdir /S /Q obj lib 2> nul
mkdir obj lib 2> nul
mkdir %OUT_LIB_DIR% 2> nul

pushd obj

set CODE_DIR="../../code"
set INCLUDES=-I../../ -I../../vulkan/include
set GCC_FLAGS=-fPIC
set GCC_FLAGS=%GCC_FLAGS% -g -O0
set GCC_FLAGS=%GCC_FLAGS% -DDEVELOPMENT_BUILD
set GXX_FLAGS=%GCC_FLAGS% -std=gnu++20
set LINK_FLAGS=-shared -Wl,-z,max-page-size=16384

REM Have a look at this compile arguments
REM /Users/thomas/Documents/android-ndk-r5b/toolchains/arm-eabi-4.4.0/prebuilt/darwin-x86/bin/arm-eabi-g++ --sysroot=/Users/thomas/Documents/android-ndk-r5b/platforms/android-8/arch-arm -march=armv7-a -mfloat-abi=softfp -mfpu=neon -Wl,--fix-cortex-a8 -fno-exceptions -fno-rtti -nostdlib -fpic -shared -o GLmove.so -O3

echo:
echo Compiling native Android code...

echo %GCC% %GCC_FLAGS% -c %NATIVE_APP_GLUE_DIR%\android_native_app_glue.c -o android_native_app_glue.o
call %GCC% %GCC_FLAGS% -c %NATIVE_APP_GLUE_DIR%\android_native_app_glue.c -o android_native_app_glue.o

echo %AR% rcs libandroid_native_app_glue.a android_native_app_glue.o
call %AR% rcs libandroid_native_app_glue.a android_native_app_glue.o

echo %GXX% --sysroot=%TOOLCHAIN%\sysroot -I%NATIVE_APP_GLUE_DIR% %INCLUDES% %GXX_FLAGS% -c %CODE_DIR%\platform.cpp -o main.o
call %GXX% --sysroot=%TOOLCHAIN%\sysroot -I%NATIVE_APP_GLUE_DIR% %INCLUDES% %GXX_FLAGS% -c %CODE_DIR%\platform.cpp -o main.o

echo %GXX% main.o -L. -landroid_native_app_glue -u ANativeActivity_onCreate -landroid -llog -laaudio %LINK_FLAGS% -o ..\%OUT_LIB_DIR%\libgame.so
call %GXX% main.o -L. -landroid_native_app_glue -u ANativeActivity_onCreate -landroid -llog -laaudio %LINK_FLAGS% -o ..\%OUT_LIB_DIR%\libgame.so

echo %GXX% --sysroot=%TOOLCHAIN%\sysroot -I%NATIVE_APP_GLUE_DIR% %INCLUDES% %GXX_FLAGS% %CODE_DIR%\engine.cpp -llog %LINK_FLAGS% -o ..\%OUT_LIB_DIR%\libengine.so
call %GXX% --sysroot=%TOOLCHAIN%\sysroot -I%NATIVE_APP_GLUE_DIR% %INCLUDES% %GXX_FLAGS% %CODE_DIR%\engine.cpp -llog %LINK_FLAGS% -o ..\%OUT_LIB_DIR%\libengine.so

popd

exit /b 0




REM ######################################################
REM Make the APK (Android PacKage)
REM ######################################################
: apk


REM ------------------------------------------------------
REM Start with a fresh bin directory

rmdir /Q /S bin intermediates 2> nul
mkdir bin intermediates 2> nul


REM ------------------------------------------------------
REM Compile resources and link them into the first unsigned
REM version of the APK. Also generates R.java into src.

call %AAPT2% compile --dir res -o intermediates\res.zip
if %errorlevel% neq 0 exit /b 1

call %AAPT2% link -I %ANDROID_PLATFORM_DIR%\android.jar --manifest AndroidManifest.xml --rename-manifest-package %PACKAGE_NAME% --debug-mode --java src -o bin\NativeActivity.unaligned.apk intermediates\res.zip
if %errorlevel% neq 0 exit /b 1


REM ------------------------------------------------------
REM Compile all java code in 'src' (including R.java) into
REM 'intermediates\classes' and pack it into a jar

mkdir intermediates\classes 2> nul
for /r src %%f in (*.java) do (
	call %JAVAC% --release 11 -d intermediates\classes -classpath %ANDROID_PLATFORM_DIR%\android.jar -sourcepath src "%%f"
	if errorlevel 1 exit /b 1
)
call %JAR% cf intermediates\classes.jar -C intermediates\classes .
if %errorlevel% neq 0 exit /b 1


REM ------------------------------------------------------
REM Compile java bytecode to dex bytecode. Reference:
REM https://developer.android.com/studio/command-line/d8

call %D8% intermediates\classes.jar --min-api 24 --classpath %ANDROID_PLATFORM_DIR%\android.jar --output bin\
if %errorlevel% neq 0 exit /b 1


REM ------------------------------------------------------
REM Add classes.dex to the root of the APK

pushd bin
call %AAPT% add NativeActivity.unaligned.apk classes.dex
popd


REM ------------------------------------------------------
REM Add the native activity and other libs to the APK

call %AAPT% add bin\NativeActivity.unaligned.apk "%AAPT_LIB_DIR%/libgame.so"
call %AAPT% add bin\NativeActivity.unaligned.apk "%AAPT_LIB_DIR%/libengine.so"

copy "%TOOLCHAIN_LIB_DIR%\libc++_shared.so" %OUT_LIB_DIR%\
call %AAPT% add bin\NativeActivity.unaligned.apk "%AAPT_LIB_DIR%/libc++_shared.so"

REM copy "..\vulkan\lib\arm64_v8a\libVkLayer_khronos_validation.so" %OUT_LIB_DIR%\
REM call %AAPT% add bin\NativeActivity.unaligned.apk "%AAPT_LIB_DIR%/libVkLayer_khronos_validation.so"


REM ------------------------------------------------------
REM Align the resources of the final APK to 4 bytes

call %ZIPALIGN% -v -f 4 bin\NativeActivity.unaligned.apk bin\NativeActivity.apk || goto ERROR


REM ------------------------------------------------------
REM Create a key and sign the APK with it

call :apk_keystore
if %errorlevel% neq 0 exit /b 1
call %APKSIGNER% sign --ks ilu.apk.keystore --ks-key-alias ilu --ks-pass pass:"94jbesTj" bin\NativeActivity.apk
if %errorlevel% neq 0 exit /b 1

exit /b 0




REM ######################################################
REM Install APK into the device
REM ######################################################
: install
REM -k argument would keep the data and cache directories
REM Only uninstall if already installed (avoids DELETE_FAILED_INTERNAL_ERROR)
call %ADB% shell pm list packages %PACKAGE_NAME% | findstr /c:"package:%PACKAGE_NAME%" > nul
if %errorlevel% equ 0 call %ADB% uninstall %PACKAGE_NAME%
call %ADB% install -r bin\NativeActivity.apk
call %ADB% shell mkdir -p %DEVICE_DATA_DIR%/
call %ADB% shell mkdir -p /sdcard/tmp
call %ADB% push ..\build\shaders.dat /sdcard/tmp
call %ADB% shell mv /sdcard/tmp/shaders.dat %DEVICE_DATA_DIR%/
call %ADB% push ..\build\assets.dat /sdcard/tmp
call %ADB% shell mv /sdcard/tmp/assets.dat %DEVICE_DATA_DIR%/
REM call %ADB% push ..\shaders\ /sdcard/tmp
REM call %ADB% shell mv /sdcard/tmp/shaders %DEVICE_DATA_DIR%/
REM call %ADB% push ..\assets\ /sdcard/tmp
REM call %ADB% shell mv /sdcard/tmp/assets %DEVICE_DATA_DIR%/
call %ADB% shell chmod -R 777 %DEVICE_DATA_DIR%/*
exit /b 0




REM ######################################################
REM Make the AAB (Android App Bundle) for Google Play
REM Requires the native libraries built by the default target.
REM ######################################################
: aab

if not exist %BUNDLETOOL_JAR% (
	echo Could not find bundletool at %BUNDLETOOL_JAR% ^(see README.md^).
	exit /b 1
)

if not exist "ilu.aab.keystore" (
	echo Could not find ilu.aab.keystore. Create it with "build.bat keystore" or copy your backup here.
	exit /b 1
)


REM ------------------------------------------------------
REM Start with a fresh intermediates directory

rmdir /Q /S intermediates 2> nul
del bin\NativeActivity.aab 2> nul
mkdir bin intermediates intermediates\assets intermediates\assets\data 2> nul


REM ------------------------------------------------------
REM Compile resources and link them in protobuf format,
REM which is what bundletool expects. Also generates R.java into src.

call %AAPT2% compile --dir res -o intermediates\res.zip
if %errorlevel% neq 0 exit /b 1

copy ..\build\shaders.dat intermediates\assets\data\ || exit /b 1
copy ..\build\assets.dat intermediates\assets\data\ || exit /b 1

call %AAPT2% link --proto-format -I %ANDROID_PLATFORM_DIR%\android.jar --manifest AndroidManifest.xml --rename-manifest-package %PACKAGE_NAME% --java src -A intermediates\assets -o intermediates\base.apk intermediates\res.zip
if %errorlevel% neq 0 exit /b 1


REM ------------------------------------------------------
REM Compile all java code in 'src' (including R.java) to dex bytecode

mkdir intermediates\classes intermediates\dex 2> nul
for /r src %%f in (*.java) do (
	call %JAVAC% --release 11 -d intermediates\classes -classpath %ANDROID_PLATFORM_DIR%\android.jar -sourcepath src "%%f"
	if errorlevel 1 exit /b 1
)
call %JAR% cf intermediates\classes.jar -C intermediates\classes .
if %errorlevel% neq 0 exit /b 1

call %D8% intermediates\classes.jar --min-api 24 --classpath %ANDROID_PLATFORM_DIR%\android.jar --output intermediates\dex\
if %errorlevel% neq 0 exit /b 1


REM ------------------------------------------------------
REM Lay out the base module as bundletool expects it:
REM   manifest\AndroidManifest.xml, dex\, lib\<abi>\, res\, resources.pb

set MODULE_DIR=intermediates\base
mkdir %MODULE_DIR% 2> nul
pushd %MODULE_DIR%
call %JAR% xf ..\base.apk
if %errorlevel% neq 0 exit /b 1
popd
mkdir %MODULE_DIR%\manifest %MODULE_DIR%\dex %MODULE_DIR%\%OUT_LIB_DIR% 2> nul
move %MODULE_DIR%\AndroidManifest.xml %MODULE_DIR%\manifest\ > nul
copy intermediates\dex\classes.dex %MODULE_DIR%\dex\ > nul

copy %OUT_LIB_DIR%\libgame.so %MODULE_DIR%\%OUT_LIB_DIR%\ || exit /b 1
copy %OUT_LIB_DIR%\libengine.so %MODULE_DIR%\%OUT_LIB_DIR%\ || exit /b 1
copy "%TOOLCHAIN_LIB_DIR%\libc++_shared.so" %MODULE_DIR%\%OUT_LIB_DIR%\ || exit /b 1
REM copy "..\vulkan\lib\arm64_v8a\libVkLayer_khronos_validation.so" %MODULE_DIR%\%OUT_LIB_DIR%\

REM M: don't add a META-INF/MANIFEST.MF to the module zip
call %JAR% cMf intermediates\base.zip -C %MODULE_DIR% .
if %errorlevel% neq 0 exit /b 1


REM ------------------------------------------------------
REM Build the bundle and sign it

call %BUNDLETOOL% build-bundle --modules=intermediates\base.zip --output=bin\NativeActivity.aab
if %errorlevel% neq 0 exit /b 1

call %JARSIGNER% -keystore ilu.aab.keystore bin\NativeActivity.aab ilu
if %errorlevel% neq 0 exit /b 1

echo Created bin\NativeActivity.aab
exit /b 0




REM ######################################################
REM Install the AAB into the device (to test the bundle):
REM generates the APKs for the connected device and installs them
REM ######################################################
: install_aab
call %ADB% shell pm list packages %PACKAGE_NAME% | findstr /c:"package:%PACKAGE_NAME%" > nul
if %errorlevel% equ 0 call %ADB% uninstall %PACKAGE_NAME%
call :apk_keystore
if %errorlevel% neq 0 exit /b 1
call %BUNDLETOOL% build-apks --bundle=bin\NativeActivity.aab --output=bin\NativeActivity.apks --overwrite --connected-device --adb=%ADB% --ks=ilu.apk.keystore --ks-key-alias=ilu --ks-pass=pass:94jbesTj --key-pass=pass:94jbesTj
if %errorlevel% neq 0 exit /b 1
call %BUNDLETOOL% install-apks --apks=bin\NativeActivity.apks --adb=%ADB%
if %errorlevel% neq 0 exit /b 1
exit /b 0




REM ######################################################
REM Create the AAB upload keystore. It is never recreated
REM by the other targets: back it up together with its password.
REM ######################################################
: keystore
if exist "ilu.aab.keystore" (
	echo ilu.aab.keystore already exists, not overwriting it.
	exit /b 1
)
call %KEYTOOL% -genkeypair -keystore ilu.aab.keystore -storetype PKCS12 -alias ilu -keyalg RSA -keysize 4096 -validity 10000 -dname "CN=ilu,O=jesusdz,C=ES"
if %errorlevel% neq 0 exit /b 1
echo Created ilu.aab.keystore. Back it up with its password: every Play upload must be signed with it.
exit /b 0




REM ######################################################
REM Create the APK signing keystore if it does not exist
REM ######################################################
:apk_keystore
if exist "ilu.apk.keystore" exit /b 0
call %KEYTOOL% -genkeypair -keystore ilu.apk.keystore -storetype PKCS12 -alias ilu -keyalg RSA -keysize 4096 -validity 10000 -dname "CN=ilu,O=jesusdz,C=ES" -storepass 94jbesTj -keypass 94jbesTj
goto :eof




REM ######################################################
REM Clean APK and compilation data
REM ######################################################
: cleanall
echo Cleaning APK data...
rmdir /Q /S intermediates bin 2> nul
del /s /q src\R.java 2> nul

: clean
echo Cleaning compilation data...
rmdir /Q /S obj lib 2> nul

exit /b 0




: ERROR

echo The last command finished with error


endlocal
