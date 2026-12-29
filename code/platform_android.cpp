
#define USE_UPDATE_THREAD 0
#define USE_AUDIO_THREAD 0 // Do not set to 1, Android invokes AAudioFillAudioBuffer from its own audio thread
#define USE_ENGINE_HOT_RELOAD 0


////////////////////////////////////////////////////////////////////////////////////////////////////
// Platform implementation types and state

struct WindowImpl
{
	ANativeWindow *nativeWindow;
};

static WindowImpl windowImpl;

static struct android_app *androidApp;

static AAudioStream *audioStream;

static const char *engineLibFilename = "libengine.so";
static const char *engineLibTmpFilename = "libengine.so";


////////////////////////////////////////////////////////////////////////////////////////////////////
// Directories

static bool IsAbsolutePath(const char *path)
{
	const bool res = *path == '/';
	return res;
}

static bool CopyApkAssetToFile(AAssetManager *assetManager, const char *assetName, const char *filepath)
{
	AAsset *asset = AAssetManager_open(assetManager, assetName, AASSET_MODE_STREAMING);
	if (!asset)
	{
		return false;
	}

	// Temporal filepath
	FilePath tmpFilepath = {};
	StrCopy(tmpFilepath.str, filepath);
	StrCat(tmpFilepath.str, ".tmp");

	bool ok = false;
	const int fd = open(tmpFilepath.str, O_CREAT | O_TRUNC | O_WRONLY, S_IRUSR | S_IWUSR);
	if (fd != -1)
	{
		ok = true;
		byte buffer[KB(64)];
		int bytesRead = 0;
		while (ok && (bytesRead = AAsset_read(asset, buffer, sizeof(buffer))) > 0)
		{
			ok = write(fd, buffer, bytesRead) == bytesRead;
		}
		ok = ok && bytesRead == 0;
		close(fd);

		// Rename temp on top of the original
		ok = ok && rename(tmpFilepath.str, filepath) == 0;
		if (!ok)
		{
			unlink(tmpFilepath.str);
		}
	}

	AAsset_close(asset);
	return ok;
}

static void InitializeDirectories(Platform &platform)
{
	// App-specific external storage: /storage/emulated/0/Android/data/<package>/files
	// (same location as /sdcard/Android/data/<package>/files, where 'build install' pushes data).
	const char *externalDir = androidApp->activity->externalDataPath;
	const char *internalDir = androidApp->activity->internalDataPath;

	bool assetsAreBundled = false;

	AAssetManager *assetManager = androidApp->activity->assetManager;
	AAssetDir *assetDir = AAssetManager_openDir(assetManager, "data");
	if (assetDir)
	{
		while (const char *assetFilename = AAssetDir_getNextFileName(assetDir))
		{
			assetsAreBundled = true;
			const FilePath assetName = MakePath("data", assetFilename);
			const FilePath filepath = MakePath(internalDir, assetFilename);
			if (!CopyApkAssetToFile(assetManager, assetName.str, filepath.str))
			{
				LOG(Error, "Could not copy bundled asset %s to %s\n", assetName.str, filepath.str);
			}
		}
		AAssetDir_close(assetDir);
	}

	if (assetsAreBundled)
	{
		DataDir = internalDir;
	}
	else
	{
		DataDir = externalDir ? externalDir : internalDir;
	}

	BinDir = DataDir;
	ProjectDir = "";

	PublishDirectories(platform);
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Window and events

static void PauseAudioDevice(PlatformAudio &audio);
static void ResumeAudioDevice(PlatformAudio &audio);

/**
 * Process the next main command.
 * enum NativeAppGlueAppCmd {
 *   UNUSED_APP_CMD_INPUT_CHANGED = 0
 *   APP_CMD_INIT_WINDOW = 1
 *   APP_CMD_TERM_WINDOW = 2
 *   APP_CMD_WINDOW_RESIZED = 3
 *   APP_CMD_WINDOW_REDRAW_NEEDED = 4
 *   APP_CMD_CONTENT_RECT_CHANGED = 5
 *   APP_CMD_GAINED_FOCUS = 6
 *   APP_CMD_LOST_FOCUS = 7
 *   APP_CMD_CONFIG_CHANGED = 8
 *   APP_CMD_LOW_MEMORY = 9
 *   APP_CMD_START = 10
 *   APP_CMD_RESUME = 11
 *   APP_CMD_SAVE_STATE = 12
 *   APP_CMD_PAUSE = 13
 *   APP_CMD_STOP = 14
 *   APP_CMD_DESTROY = 15
 *   APP_CMD_WINDOW_INSETS_CHANGED = 16
 * }
 */
static void AndroidHandleAppCommand(struct android_app *app, int32_t cmd)
{
	Platform *platform = (Platform*)app->userData;

	switch (cmd)
	{
		case APP_CMD_INIT_WINDOW:
			// The window is being shown, get it ready.
			ASSERT(app->window != NULL);
			if (app->window && app->window != windowImpl.nativeWindow)
			{
				windowImpl.nativeWindow = app->window;
				// No swapchain owns this window yet, so this is still the real window size.
				// It must be non-zero for the engine to create the swapchain (TERM_WINDOW zeroes it).
				platform->window.width = ANativeWindow_getWidth(app->window);
				platform->window.height = ANativeWindow_getHeight(app->window);
				const PlatformEvent event = { .type = PlatformEventTypeWindowWasCreated };
				SendPlatformEvent(*platform, event);
			}
			break;
		case APP_CMD_TERM_WINDOW:
			// The window is being hidden or closed, clean it up.
			platform->window = {};
			platform->window.impl = &windowImpl;
			windowImpl.nativeWindow = NULL;
			{
				const PlatformEvent event = { .type = PlatformEventTypeWindowWillDestroy };
				SendPlatformEvent(*platform, event);
			}
			break;
		//case APP_CMD_WINDOW_RESIZED:
			// Ignored. ANativeWindow_getWidth/Height return the size of the window buffers, which
			// the swapchain sets to its own (downscaled, pre-rotated) extent, so comparing them
			// with the window size recreated the swapchain on every resize (one comes right after
			// INIT_WINDOW). The window can't really change size: it's landscape only (a 180 degree
			// flip makes vkQueuePresentKHR return VK_SUBOPTIMAL_KHR, which recreates the swapchain)
			// and other changes (e.g. foldables) restart the activity, creating a new window.
		//case APP_CMD_WINDOW_REDRAW_NEEDED: break;
		//case APP_CMD_CONTENT_RECT_CHANGED: break;
		case APP_CMD_GAINED_FOCUS:
			{
				const PlatformEvent event = { .type = PlatformEventTypeWindowFocusGained };
				SendPlatformEvent(*platform, event);
			}
			ResumeAudioDevice(platform->audio);
			break;
		case APP_CMD_LOST_FOCUS:
			{
				const PlatformEvent event = { .type = PlatformEventTypeWindowFocusLost };
				SendPlatformEvent(*platform, event);
			}
			PauseAudioDevice(platform->audio);
			break;
		//case APP_CMD_CONFIG_CHANGED: break;
		//case APP_CMD_LOW_MEMORY: break;
		//case APP_CMD_START: break;
		//case APP_CMD_RESUME: break;
		//case APP_CMD_SAVE_STATE: break;
		case APP_CMD_PAUSE:
			{
				// Gets activated at APP_CMD_INIT_WINDOW
			}
			break;
		//case APP_CMD_STOP: break;
		//case APP_CMD_DESTROY: break;
		//case APP_CMD_WINDOW_INSETS_CHANGED: break;
		default:
			//LOG( Info, "UNKNOWN ANDROID COMMAND: %d\n", cmd);
			break;
	}
	//LOG( Info, "ANDROID APP COMMAND: %d\n", cmd);
}

static int32_t AndroidHandleInputEvent(struct android_app *app, AInputEvent *event)
{
	Platform *platform = (Platform*)app->userData;

	if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION)
	{
		const int32_t actionAndPointer = AMotionEvent_getAction( event );
		const uint32_t action = actionAndPointer & AMOTION_EVENT_ACTION_MASK;
		const uint32_t pointerIndex = (actionAndPointer & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
		const uint32_t pointerId = AMotionEvent_getPointerId(event, pointerIndex);
		const uint32_t pointerCount = AMotionEvent_getPointerCount(event);
		const float x = AMotionEvent_getX(event, pointerIndex);
		const float y = AMotionEvent_getY(event, pointerIndex);

		const u32 touchCount = ARRAY_COUNT(platform->window.touches);

		PlatformEvent touchEvent = { .type = PlatformEventTypeTouch };

		switch( action )
		{
			case AMOTION_EVENT_ACTION_DOWN:
			case AMOTION_EVENT_ACTION_POINTER_DOWN:
			case AMOTION_EVENT_ACTION_UP:
			case AMOTION_EVENT_ACTION_POINTER_UP:
				if (pointerId < touchCount)
				{
					const bool down = action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN;
					touchEvent.touch = { pointerId, down ? TOUCH_STATE_PRESS : TOUCH_STATE_RELEASE, x, y };
					SendPlatformEvent(*platform, touchEvent);
				}
				break;
			case AMOTION_EVENT_ACTION_MOVE:
				// On move ements, we are meant to handle all pointers in the gesture
				for (u32 pointerIndex = 0; pointerIndex < pointerCount; ++pointerIndex)
				{
					const uint32_t pointerId = AMotionEvent_getPointerId(event, pointerIndex);
					if (pointerId >= touchCount) { continue; }
					const float x = AMotionEvent_getX(event, pointerIndex);
					const float y = AMotionEvent_getY(event, pointerIndex);
					touchEvent.touch = { pointerId, TOUCH_STATE_PRESSED, x, y };
					SendPlatformEvent(*platform, touchEvent);
				}
				break;
			case AMOTION_EVENT_ACTION_CANCEL:
				// The system took over the gesture: no UP follows, so release every pointer in it
				for (u32 pointerIndex = 0; pointerIndex < pointerCount; ++pointerIndex)
				{
					const uint32_t pointerId = AMotionEvent_getPointerId(event, pointerIndex);
					if (pointerId >= touchCount) { continue; }
					touchEvent.touch = { pointerId, TOUCH_STATE_RELEASE, AMotionEvent_getX(event, pointerIndex), AMotionEvent_getY(event, pointerIndex) };
					SendPlatformEvent(*platform, touchEvent);
				}
				break;
		}
		return 1;
	}
	else if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY && AKeyEvent_getKeyCode(event) == AKEYCODE_BACK)
	{
		const int32_t action = AKeyEvent_getAction(event);
		const bool press = action == AKEY_EVENT_ACTION_DOWN && AKeyEvent_getRepeatCount(event) == 0;
		if (press || action == AKEY_EVENT_ACTION_UP)
		{
			const PlatformEvent keyEvent = {
				.type = PlatformEventTypeKeyPress,
				.keyPress = {
					.code = K_ESCAPE,
					.state = press ? KEY_STATE_PRESS : KEY_STATE_RELEASE,
				},
			};
			SendPlatformEvent(*platform, keyEvent);
		}
		return 1; // Unhandled, NativeActivity would finish the activity
	}
	return 0;
}

static void AndroidMoveTaskToBack()
{
	JavaVM *vm = androidApp->activity->vm;
	JNIEnv *env;
	vm->AttachCurrentThread(&env, NULL);
	jobject activity = androidApp->activity->clazz;
	jmethodID method = env->GetMethodID(env->GetObjectClass(activity), "moveTaskToBack", "(Z)Z");
	env->CallBooleanMethod(activity, method, JNI_TRUE);
	vm->DetachCurrentThread(); // Also frees the local references
}

// Tells MainActivity (Java) that the first frame was rendered, so it can let its window be
// drawn, which dismisses the splash screen. Until then the splash screen stays on screen.
static void AndroidFrameRendered()
{
	static bool firstFrameReported = false;
	if ( firstFrameReported )
	{
		return;
	}
	firstFrameReported = true;

	JavaVM *vm = androidApp->activity->vm;
	JNIEnv *env;
	vm->AttachCurrentThread(&env, NULL);
	jobject activity = androidApp->activity->clazz;
	jmethodID method = env->GetMethodID(env->GetObjectClass(activity), "onFirstFrameRendered", "()V");
	env->CallVoidMethod(activity, method);
	vm->DetachCurrentThread(); // Also frees the local references
}

static bool InitializeWindow(Window &window, u32 width, u32 height, const char *title)
{
	ZeroStruct(&window);
	window.width = width;
	window.height = height;

	ZeroStruct(&windowImpl);
	window.impl = &windowImpl;

	// The native window is provided later through the APP_CMD_INIT_WINDOW app command.

	return true;
}

static void CleanupWindow(Window &window)
{
}

static void ShowPlatformWindow(Window &window)
{
}

static void SetWindowTitle(const char *title)
{
}

static void PlatformWakeMainThread()
{
	// No-op: the event loop polls without blocking (ALooper_pollOnce with a zero
	// timeout), so the main loop re-checks keepRunning every iteration on its own.
}

static void PlatformUpdateEventLoop(Platform &platform)
{
	// Read all pending events.
	int ident;
	int events;
	struct android_poll_source* source;

	const int kWaitForever = -1;
	const int kDontWait = 0;
	// ALooper_pollOnce returns ALOOPER_POLL_CALLBACK when it only dispatched callbacks,
	// so keep polling in that case too (this is what ALooper_pollAll did internally).
	while ((ident=ALooper_pollOnce(kDontWait, NULL, &events, (void**)&source)) >= 0 || ident == ALOOPER_POLL_CALLBACK)
	{
		if (ident == ALOOPER_POLL_CALLBACK)
		{
			continue;
		}

		// Process this event.
		if (source != NULL)
		{
			source->process(androidApp, source);
		}

		// Check if we are exiting.
		if (androidApp->destroyRequested != 0)
		{
			LOG(Info, "androidApp->destroyRequesteds\n");
			PlatformQuit();
		}
	}
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Gamepad

static bool InitializeGamepad(Platform &platform)
{
	LOG(Info, "Input system initialization:\n");

	LOG(Info, "- Missing implementation\n");

	return false;
}

static void UpdateGamepad(Platform &platform)
{
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// File watching

static bool WatchDirectory(Platform &platform, const char *path, bool recursive)
{
	LOG(Info, "- Missing implementation\n");

	return false;
}

static void UpdateFileWatcher(Platform &platform)
{
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Audio

static aaudio_data_callback_result_t AAudioFillAudioBuffer(AAudioStream *stream, void *userData, void *audioData, int32_t numFrames)
{
	Platform &platform = *(Platform*)userData;
	PlatformAudio &audio = platform.audio;

	AudioBuffer audioBuffer = {};
	audioBuffer.framesPerSecond = audio.framesPerSecond;
	audioBuffer.frameCount = numFrames;
	audioBuffer.samples = (i16*)audioData;
	platform.EngineRenderAudio(platform.host, audioBuffer);

	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static bool InitializeAudioDevice(Platform &platform)
{
	PlatformAudio &audio = platform.audio;

	AAudioStreamBuilder *builder;
	aaudio_result_t result = AAudio_createStreamBuilder(&builder);
	if ( result == AAUDIO_OK )
	{
		const int32_t deviceId = 0;
		AAudioStreamBuilder_setDeviceId(builder, deviceId);
		AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
		AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
		AAudioStreamBuilder_setSampleRate(builder, audio.framesPerSecond);
		AAudioStreamBuilder_setChannelCount(builder, audio.channelCount);
		AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
		AAudioStreamBuilder_setBufferCapacityInFrames(builder, audio.latencyFrames);
		AAudioStreamBuilder_setDataCallback(builder, AAudioFillAudioBuffer, &platform);

		AAudioStream *stream;
		result = AAudioStreamBuilder_openStream(builder, &stream);
		if ( result == AAUDIO_OK )
		{
			LOG(Info, "- AAudioStream created successfully!\n");

			// TODO(jesus): Perform checks?
			// aaudio_format_t dataFormat = AAudioStream_getDataFormat(stream);
			// if (dataFormat == AAUDIO_FORMAT_PCM_I16) { }

			const int32_t streamSampleRate = AAudioStream_getSampleRate(stream);
			if ( streamSampleRate != (int32_t)audio.framesPerSecond ) {
				LOG(Warning, "- AAudioStream runs at %d Hz instead of %u Hz, audio will play off-pitch\n", streamSampleRate, audio.framesPerSecond);
			}

			result = AAudioStream_requestStart(stream);
			if ( result == AAUDIO_OK )
			{
				LOG(Info, "- AAudioStream is playing...\n");
				audioStream = stream;
				audio.state = AudioStatePlaying;
			}
			else
			{
				LOG(Error, "- Error starting AAudioStream\n");
			}
		}
		else
		{
			LOG(Error, "- Error creating an AAudioStream\n");
		}

		AAudioStreamBuilder_delete(builder);
	}
	else
	{
		LOG(Error, "- Error creating an AAudioStreamBuilder\n");
	}

	return audio.state != AudioStateUninitialized;
}

static void PauseAudioDevice(PlatformAudio &audio)
{
	if ( audio.state == AudioStatePlaying )
	{
		if ( AAudioStream_requestPause(audioStream) == AAUDIO_OK ) {
			audio.state = AudioStateStopped;
		} else {
			LOG(Warning, "Error pausing AAudioStream\n");
		}
	}
}

static void ResumeAudioDevice(PlatformAudio &audio)
{
	if ( audio.state == AudioStateStopped )
	{
		if ( AAudioStream_requestStart(audioStream) == AAUDIO_OK ) {
			audio.state = AudioStatePlaying;
		} else {
			LOG(Warning, "Error resuming AAudioStream\n");
		}
	}
}

static void WaitForAudioDevice(Platform &platform)
{
	// Unused: AAudio drives playback from its own thread, so USE_AUDIO_THREAD
	// is 0 here and there is no audio thread of ours to pace.
}

static void UpdateAudioDevice(Platform &platform)
{
	// NOTE(jesus): AAudio makes an async call to AAudioFillAudioBuffer.
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Entry point

void android_main(struct android_app* app)
{
	androidApp = app;
	app->onAppCmd = AndroidHandleAppCommand;
	app->onInputEvent = AndroidHandleInputEvent;
	app->userData = &platform;

	Main(0, nullptr);

	ANativeActivity_finish(app->activity);
}
