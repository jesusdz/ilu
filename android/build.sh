#!/bin/sh

source ./environment.sh


##########################################################
# Target to build
##########################################################

target=$1
if [[ ${target} = "" ]]; then
	target="build"
fi

apk_keystore() {
	if [ ! -f "ilu.apk.keystore" ]; then
		${KEYTOOL} -genkeypair -keystore ilu.apk.keystore -storetype PKCS12 -alias ilu -keyalg RSA -keysize 4096 -validity 10000 -dname "CN=ilu,O=jesusdz,C=ES" -storepass 94jbesTj -keypass 94jbesTj
	fi
}


##########################################################
# Compile the C native library
##########################################################

if [[ ${target} = "build" ]]; then

	rm -rf obj lib
	mkdir obj lib
	mkdir lib/arm64-v8a

	echo "Pushd..."
	pushd obj
	echo ""

	CODE_DIR="../../code"
	INCLUDES="-I../../ -I../../vulkan/include"
	GCC_FLAGS="-fPIC"
	GCC_FLAGS="${GCC_FLAGS} -g -O0" # With debug info
	GCC_FLAGS="${GCC_FLAGS} -DDEVELOPMENT_BUILD"
	GXX_FLAGS="${GCC_FLAGS} -std=gnu++20"
	LDD_FLAGS="-Wl,--build-id=sha1 -Wl,-z,max-page-size=16384"

	echo "android_native_app_glue.o:"
	echo ${GCC} ${GCC_FLAGS} -c ${NATIVE_APP_GLUE_DIR}/android_native_app_glue.c -o android_native_app_glue.o
	${GCC} ${GCC_FLAGS} -c ${NATIVE_APP_GLUE_DIR}/android_native_app_glue.c -o android_native_app_glue.o
	echo ""

	echo "android_native_app_glue.a:"
	echo ${AR} rcs libandroid_native_app_glue.a android_native_app_glue.o
	${AR} rcs libandroid_native_app_glue.a android_native_app_glue.o
	echo ""

	echo "main.o:"
	echo ${GXX} -I${NATIVE_APP_GLUE_DIR} ${INCLUDES} ${GXX_FLAGS} -c ${CODE_DIR}/platform.cpp -o main.o
	${GXX} -I${NATIVE_APP_GLUE_DIR} ${INCLUDES} ${GXX_FLAGS} -c ${CODE_DIR}/platform.cpp -o main.o
	echo ""

	echo "libgame.so:"
	echo ${GXX} ${LDD_FLAGS} main.o -L. -landroid_native_app_glue -u ANativeActivity_onCreate -landroid -llog -laaudio -shared -o ../${OUT_LIB_DIR}/libgame.so
	${GXX} ${LDD_FLAGS} main.o -L. -landroid_native_app_glue -u ANativeActivity_onCreate -landroid -llog -laaudio -shared -o ../${OUT_LIB_DIR}/libgame.so
	echo ""

	echo "libengine.so:"
	echo ${GXX} -I${NATIVE_APP_GLUE_DIR} ${INCLUDES} ${GXX_FLAGS} ${LDD_FLAGS} ${CODE_DIR}/engine.cpp -llog -shared -o ../${OUT_LIB_DIR}/libengine.so
	${GXX} -I${NATIVE_APP_GLUE_DIR} ${INCLUDES} ${GXX_FLAGS} ${LDD_FLAGS} ${CODE_DIR}/engine.cpp -llog -shared -o ../${OUT_LIB_DIR}/libengine.so
	echo ""

	echo "Popd..."
	popd
	echo ""

fi


##########################################################
# Make the APK (Android PacKage)
##########################################################

if [[ ${target} = "apk" ]]; then
	echo Building the APK

    # ----------------------------------------------------
    # Start with a fresh bin directory
	rm -rf bin
	mkdir bin

	# ----------------------------------------------------
	# Generate the R.java file into the src directory

	${AAPT} package -v -f -m -S res -J src -M AndroidManifest.xml -I ${ANDROID_PLATFORM_DIR}/android.jar

	# ----------------------------------------------------
	# Compile all java code in 'src' (including R.java) to 'obj/classes'

	rm -rf obj/classes
	mkdir -p obj/classes
	${JAVAC} --release 11 -d obj/classes -classpath ${ANDROID_PLATFORM_DIR}/android.jar -sourcepath src $(find src -name '*.java')

	# ----------------------------------------------------
	# Compile java bytecode to dex bytecode. Reference
	# https://developer.android.com/studio/command-line/d8

	${D8} $(find obj/classes -name '*.class') --min-api 24 --classpath ${ANDROID_PLATFORM_DIR}/android.jar --output bin/

	# ----------------------------------------------------
	# Generate the first unsigned version of the APK

	${AAPT} package -v -f -M AndroidManifest.xml -S res -I ${ANDROID_PLATFORM_DIR}/android.jar --rename-manifest-package ${PACKAGE_NAME} --debug-mode -F bin/NativeActivity.unaligned.apk bin/

	# ------------------------------------------------------
	# Add the native activity and other libs to the APK

	${AAPT} add bin/NativeActivity.unaligned.apk "${OUT_LIB_DIR}/libgame.so"
	${AAPT} add bin/NativeActivity.unaligned.apk "${OUT_LIB_DIR}/libengine.so"
	cp "${TOOLCHAIN_LIB_DIR}/libc++_shared.so" ${OUT_LIB_DIR}
	${AAPT} add bin/NativeActivity.unaligned.apk "${OUT_LIB_DIR}/libc++_shared.so"
	#cp "../vulkan/lib/arm64_v8a/libVkLayer_khronos_validation.so" ${OUT_LIB_DIR}
	#${AAPT} add bin/NativeActivity.unaligned.apk "${OUT_LIB_DIR}/libVkLayer_khronos_validation.so"


	# ------------------------------------------------------
	# Align the resources of the final APK to 4 bytes

	${ZIPALIGN} -v -f 4 bin/NativeActivity.unaligned.apk bin/NativeActivity.apk #|| goto ERROR


	# ------------------------------------------------------
	# Create a key and sign the APK with it

	apk_keystore || exit 1
	${APKSIGNER} sign --ks ilu.apk.keystore --ks-key-alias ilu --ks-pass pass:"94jbesTj" bin/NativeActivity.apk || exit 1

fi


##########################################################
# Install APK into the device
##########################################################

if [[ ${target} = "install" ]]; then
	echo Installing application
	# -k argument would keep the data and cache directories
	if ${ADB} shell pm list packages ${PACKAGE_NAME} | grep -qx "package:${PACKAGE_NAME}"; then
		${ADB} uninstall ${PACKAGE_NAME}
	fi
	${ADB} install -r bin/NativeActivity.apk
	${ADB} shell mkdir -p ${DEVICE_DATA_DIR}/
	${ADB} shell chmod o+rwx ${DEVICE_DATA_DIR}
	${ADB} push ../build/shaders.dat ${DEVICE_DATA_DIR}/
	${ADB} shell chmod o+r ${DEVICE_DATA_DIR}/shaders.dat
	${ADB} push ../build/assets.dat ${DEVICE_DATA_DIR}/
	${ADB} shell chmod o+r ${DEVICE_DATA_DIR}/assets.dat
	#${ADB} push ../build/shaders/ ${DEVICE_DATA_DIR}/
	#${ADB} shell chmod o+rwx ${DEVICE_DATA_DIR}/shaders
fi


##########################################################
# Make the AAB (Android App Bundle) for Google Play
# Requires the native libraries built by the default target.
##########################################################

if [[ ${target} = "aab" ]]; then
	echo Building the AAB

	if [ ! -f "${BUNDLETOOL_JAR}" ]; then
		echo "Could not find bundletool at ${BUNDLETOOL_JAR} (see README.md)."
		exit 1
	fi

	if [ ! -f "ilu.aab.keystore" ]; then
		echo "Could not find ilu.aab.keystore. Create it with './build.sh keystore' or copy your backup here."
		exit 1
	fi

	# ----------------------------------------------------
	# Start with a fresh intermediates directory

	rm -rf intermediates bin/NativeActivity.aab
	mkdir -p bin intermediates/assets/data

	# ----------------------------------------------------
	# Compile resources and link them in protobuf format,
	# which is what bundletool expects. Also generates R.java into src.

	${AAPT2} compile --dir res -o intermediates/res.zip || exit 1
	cp ../build/shaders.dat intermediates/assets/data || exit 1
	cp ../build/assets.dat intermediates/assets/data || exit 1
	${AAPT2} link --proto-format -I ${ANDROID_PLATFORM_DIR}/android.jar --manifest AndroidManifest.xml --rename-manifest-package ${PACKAGE_NAME} --java src -A intermediates/assets -o intermediates/base.apk intermediates/res.zip || exit 1

	# ----------------------------------------------------
	# Compile all java code in 'src' (including R.java) to dex bytecode

	mkdir -p intermediates/classes intermediates/dex
	${JAVAC} --release 11 -d intermediates/classes -classpath ${ANDROID_PLATFORM_DIR}/android.jar -sourcepath src $(find src -name '*.java') || exit 1
	${D8} $(find intermediates/classes -name '*.class') --min-api 24 --classpath ${ANDROID_PLATFORM_DIR}/android.jar --output intermediates/dex/ || exit 1

	# ----------------------------------------------------
	# Lay out the base module as bundletool expects it:
	#   manifest/AndroidManifest.xml, dex/, lib/<abi>/, res/, resources.pb

	MODULE_DIR=intermediates/base
	mkdir -p ${MODULE_DIR}
	pushd ${MODULE_DIR} > /dev/null
	${JAR} xf ../base.apk || exit 1
	popd > /dev/null
	mkdir -p ${MODULE_DIR}/manifest ${MODULE_DIR}/dex ${MODULE_DIR}/${OUT_LIB_DIR}
	mv ${MODULE_DIR}/AndroidManifest.xml ${MODULE_DIR}/manifest/
	cp intermediates/dex/classes.dex ${MODULE_DIR}/dex/

	cp "${OUT_LIB_DIR}/libgame.so" ${MODULE_DIR}/${OUT_LIB_DIR}/ || exit 1
	cp "${OUT_LIB_DIR}/libengine.so" ${MODULE_DIR}/${OUT_LIB_DIR}/ || exit 1
	cp "${TOOLCHAIN_LIB_DIR}/libc++_shared.so" ${MODULE_DIR}/${OUT_LIB_DIR}/ || exit 1
	#cp "../vulkan/lib/arm64_v8a/libVkLayer_khronos_validation.so" ${MODULE_DIR}/${OUT_LIB_DIR}/

	# M: don't add a META-INF/MANIFEST.MF to the module zip
	${JAR} cMf intermediates/base.zip -C ${MODULE_DIR} . || exit 1

	# ----------------------------------------------------
	# Build the bundle and sign it

	${BUNDLETOOL} build-bundle --modules=intermediates/base.zip --output=bin/NativeActivity.aab || exit 1

	${JARSIGNER} -keystore ilu.aab.keystore bin/NativeActivity.aab ilu || exit 1

	echo "Created bin/NativeActivity.aab"
fi


##########################################################
# Install the AAB into the device (to test the bundle):
# generates the APKs for the connected device and installs them
##########################################################

if [[ ${target} = "install-aab" ]]; then
	echo Installing application from the AAB
	if ${ADB} shell pm list packages ${PACKAGE_NAME} | grep -qx "package:${PACKAGE_NAME}"; then
		${ADB} uninstall ${PACKAGE_NAME}
	fi
	apk_keystore || exit 1
	${BUNDLETOOL} build-apks --bundle=bin/NativeActivity.aab --output=bin/NativeActivity.apks --overwrite --connected-device --adb=${ADB} --ks=ilu.apk.keystore --ks-key-alias=ilu --ks-pass=pass:94jbesTj --key-pass=pass:94jbesTj || exit 1
	${BUNDLETOOL} install-apks --apks=bin/NativeActivity.apks --adb=${ADB} || exit 1
fi


##########################################################
# Clean APK and compilation data
##########################################################

if [[ ${target} = "cleanall" ]]; then
	rm -rf bin obj lib 2>/dev/null
	rm -rf bin intermediates 2>/dev/null
	find src -name R.java -delete
fi

if [[ ${target} = "keystore" ]]; then
	# The AAB upload keystore is never recreated by the other targets: back it up together with its password.
	if [ -f "ilu.aab.keystore" ]; then
		echo "ilu.aab.keystore already exists, not overwriting it."
		exit 1
	fi
	${KEYTOOL} -genkeypair -keystore ilu.aab.keystore -storetype PKCS12 -alias ilu -keyalg RSA -keysize 4096 -validity 10000 -dname "CN=ilu,O=jesusdz,C=ES" || exit 1
	echo "Created ilu.aab.keystore. Back it up with its password: every Play upload must be signed with it."
fi

if [[ ${target} = "clean" ]]; then
	rm -rf bin obj lib intermediates 2>/dev/null
fi

