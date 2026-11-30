#!/bin/sh

##########################################################
# Environment variables
##########################################################

JAVA_HOME=${JAVA_HOME:-/path/to/java/home}
ANDROID_HOME=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-/path/to/android/home}}

if [ ! -d "${JAVA_HOME}" ]; then
	echo "Configure JAVA_HOME in environment.sh."
	exit -1
fi

if [ ! -d "${ANDROID_HOME}" ]; then
	echo "Configure ANDROID_HOME in environment.sh."
	exit -1
fi

# Application ID used to install/identify the app on the device.
# (The Java package of MainActivity is declared in its own source
# file and in AndroidManifest.xml; it doesn't need to match this.)
PACKAGE_NAME=dev.ilustudio.test
DEVICE_DATA_DIR=/sdcard/Android/data/${PACKAGE_NAME}/files

# Directories
BUILD_TOOLS=${ANDROID_HOME}/build-tools/36.0.0
PLATFORM_TOOLS=${ANDROID_HOME}/platform-tools
ANDROID_PLATFORM_DIR=${ANDROID_HOME}/platforms/android-36
case "$(uname -s)" in
	Darwin) HOST=darwin-x86_64 ;;
	Linux)  HOST=linux-x86_64 ;;
	*)
		echo "Unsupported host platform: $(uname -s)"
		exit -1
		;;
esac
TARGET=aarch64-linux-android33
NDK=${ANDROID_HOME}/ndk/30.0.16248370
TOOLCHAIN=${NDK}/toolchains/llvm/prebuilt/${HOST}
TOOLCHAIN_LIB_DIR=${TOOLCHAIN}/sysroot/usr/lib/aarch64-linux-android
NATIVE_APP_GLUE_DIR=${NDK}/sources/android/native_app_glue
OUT_LIB_DIR=lib/arm64-v8a

# Tools
GCC="${TOOLCHAIN}/bin/clang -target ${TARGET} -march=armv8-a --sysroot=${TOOLCHAIN}/sysroot"
GXX="${TOOLCHAIN}/bin/clang++ -target ${TARGET} -march=armv8-a --sysroot=${TOOLCHAIN}/sysroot"
AR="${TOOLCHAIN}/bin/llvm-ar"
ADB=${PLATFORM_TOOLS}/adb
AAPT=${BUILD_TOOLS}/aapt
JAVAC=${JAVA_HOME}/bin/javac
JAR=${JAVA_HOME}/bin/jar
D8=${BUILD_TOOLS}/d8
KEYTOOL=${JAVA_HOME}/bin/keytool
APKSIGNER=${BUILD_TOOLS}/apksigner
AAPT2=${BUILD_TOOLS}/aapt2
JARSIGNER=${JAVA_HOME}/bin/jarsigner
# bundletool (only needed for the aab targets) is not part of the Android SDK.
# Download it from https://github.com/google/bundletool/releases
BUNDLETOOL_JAR=${BUNDLETOOL_JAR:-${ANDROID_HOME}/bundletool/bundletool.jar}
BUNDLETOOL="${JAVA_HOME}/bin/java -jar ${BUNDLETOOL_JAR}"
ZIPALIGN=${BUILD_TOOLS}/zipalign
LLDB=${TOOLCHAIN}/bin/lldb.sh
LLDB_SERVER=${TOOLCHAIN}/lib/clang/21/lib/linux/aarch64/lldb-server

