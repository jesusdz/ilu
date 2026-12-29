#include "ilu.h"

#define ILU_GFX_FUNCTION_PROTOTYPES
#include "ilu_gfx.h"

#include "platform.h"

////////////////////////////////////////////////////////////////////////////////////////////////////
// Platform types

enum PlatformAudioState : u32
{
	AudioStateUninitialized,
	AudioStateStopped,
	AudioStatePlaying,
	AudioStateResync,
};

struct PlatformAudio
{
	// Config
	u32 channelCount;
	u32 bytesPerSample;
	u32 framesPerSecond;

	u32 latencyMillis;  // Audio kept queued ahead of playback (delay before a new sound is heard)
	u32 latencyFrames;  // Same, in frames

	u32 outputBufferBytes; // Size of outputSamples: one second

	volatile_u32 state;

	i16 *outputSamples;
};

enum PlatformEventType
{
	PlatformEventTypeWindowWasCreated,
	PlatformEventTypeWindowWillDestroy,
	PlatformEventTypeWindowResize,
	PlatformEventTypeWindowVisibility,
	PlatformEventTypeWindowFocusLost,
	PlatformEventTypeWindowFocusGained,
	PlatformEventTypeKeyPress,
	PlatformEventTypeMouseClick,
	PlatformEventTypeMouseMove,
	PlatformEventTypeMouseWheel,
	PlatformEventTypeTouch,
	PlatformEventTypeCount,
};

struct PlatformEventWindowResize
{
	u16 width, height;
};

struct PlatformEventWindowVisibility
{
	bool hidden;
};

struct PlatformEventKeyPress
{
	Key code;
	KeyState state;
};

struct PlatformEventMouseClick
{
	MouseButton button;
	ButtonState state;
};

struct PlatformEventMouseMove
{
	int2 pos;
};

struct PlatformEventMouseWheel
{
	int2 delta;
};

// TOUCH_STATE_PRESSED reports a move of a touch that is already down
struct PlatformEventTouch
{
	u32 index;
	TouchState state;
	f32 x, y;
};

struct PlatformEvent
{
	PlatformEventType type;
	union
	{
		PlatformEventWindowResize windowResize;
		PlatformEventWindowVisibility windowVisibility;
		PlatformEventKeyPress keyPress;
		PlatformEventMouseClick mouseClick;
		PlatformEventMouseMove mouseMove;
		PlatformEventMouseWheel mouseWheel;
		PlatformEventTouch touch;
	};
};

#define MAX_SCRATCH_ARENAS 8

struct Platform
{
	u32 globalMemorySize = MB(64);
	u32 frameMemorySize = MB(16);
	u32 stringMemorySize = KB(16);
	u32 dataMemorySize = MB(16);

	void (*EngineModuleLoaded)(Host &);
	void (*EngineModuleUnloading)(Host &);
	bool (*EngineInitializeSystems)(Host &);
	void (*EngineFrame)(Host &);
	void (*EngineRenderAudio)(Host &, AudioBuffer &audioBuffer);
	void (*EngineCleanupSystems)(Host &);
	bool (*EngineWindowInitialize)(Host &);
	void (*EngineWindowCleanup)(Host &);
	u32 (*EngineGetStateSignature)();

	void *userData;

	// Platform components

	Arena globalArena;
	Arena frameArena;
	Arena stringArena;
	Arena dataArena;

	Arena scratchArenas[MAX_SCRATCH_ARENAS];
	volatile_u32 scratchArenaLockMask;

	DynamicLibrary engineLib;

	u32 engineStateSignature;
	bool engineStateSignatureInitialized;

	StringInterning stringInterning;
	Window window;
	Gamepad gamepad;
	PlatformAudio audio;

	volatile_i64 eventTail;
	volatile_i64 eventHead;
	PlatformEvent events[128];

	bool keyPendingRelease[K_COUNT];
	bool mouseButtonPendingRelease[MOUSE_BUTTON_COUNT];
	bool touchPendingRelease[ARRAY_COUNT(Window::touches)];

	volatile bool paused;
	volatile bool keepRunning;
	volatile bool windowInitialized;
	volatile_u32 inSizeMove; // Main thread is inside a modal size/move loop

	Semaphore updateThreadFinishSemaphore;
	Mutex renderLock;

	bool audioThreadStarted;
	volatile bool audioThreadPaused;
	Semaphore audioThreadPauseSemaphore;
	Semaphore audioThreadFinishSemaphore;

	// API exposed to the engine
	Host host;
};

static Platform platform = {};


////////////////////////////////////////////////////////////////////////////////////////////////////
// Thread IDs

#define WORK_QUEUE_WORKER_COUNT 8

enum PlatformThreadID // Not ThreadID: macOS CoreServices (pulled by AppKit) typedefs that name
{
	THREAD_ID_UPDATE,
	THREAD_ID_AUDIO,
	THREAD_ID_WORKER_0,
	THREAD_ID_WORKER_LAST = THREAD_ID_WORKER_0 + WORK_QUEUE_WORKER_COUNT - 1,
};


////////////////////////////////////////////////////////////////////////////////////////////////////
// Per-platform interface
//
// These functions are implemented by the platform-specific file included further below
// (platform_win32.cpp, platform_linux.cpp, platform_android.cpp or platform_macos.mm). Each platform file
// additionally provides:
// - The USE_UPDATE_THREAD, USE_AUDIO_THREAD and USE_ENGINE_HOT_RELOAD macros
// - The WindowImpl struct
// - The engineLibFilename / engineLibTmpFilename constants
// - The program entry point (main / android_main), which calls Main below

constexpr u32 MIN_WINDOW_WIDTH = 320;
constexpr u32 MIN_WINDOW_HEIGHT = 180;
constexpr f32 HIDDEN_FRAME_SECONDS = 1.0f / 30.0f;

static bool IsAbsolutePath(const char *path);
static void InitializeDirectories(Platform &platform);
static bool InitializeWindow(Window &window, u32 width = 1280, u32 height = 720, const char *title = "ilu");
static void CleanupWindow(Window &window);
static void ShowPlatformWindow(Window &window);
static void SetWindowTitle(const char *title);
static void PlatformUpdateEventLoop(Platform &platform);
static bool InitializeGamepad(Platform &platform);
static void UpdateGamepad(Platform &platform);
static bool WatchDirectory(Platform &platform, const char *path, bool recursive);
static void UpdateFileWatcher(Platform &platform);
static bool InitializeAudioDevice(Platform &platform);
static void UpdateAudioDevice(Platform &platform);
static void WaitForAudioDevice(Platform &platform);
static void PlatformQuit();
static void PlatformWakeMainThread();

// Common entry point called by the platform entry points
static int Main(int argc, char **argv);


////////////////////////////////////////////////////////////////////////////////////////////////////
// Directories

static const char *BinDir = "";
static const char *DataDir = "";
static const char *AssetDir = "";
static const char *ProjectDir = "";

static void CanonicalizePath(char *path)
{
	struct PathPart
	{
		char *str;
		int len;
	};

	PathPart parts[32] = {};
	u32 partCount = 0;

	char *ptr = path;

	PathPart *currentPart = &parts[partCount++];
	currentPart->str = ptr;

	const bool addRootSeparator = (*ptr == '/');

	// Split path in parts
	// NOTE: This replaces separators by '\0' for easier string comparisons later
	while (*ptr) {
		if (*ptr == '/') {
			*ptr = 0;
			if (currentPart->len > 0) {
				ASSERT(partCount < ARRAY_COUNT(parts));
				currentPart = &parts[partCount++];
			}
			currentPart->str = ptr + 1;
		} else {
			currentPart->len++;
		}
		ptr++;
	}

	//LOG(Debug, "Directory parts:\n");
	//for (u32 i = 0; i < partCount; ++i) {
	//	LOG(Debug, "- %.*s\n", parts[i].len,  parts[i].str);
	//}

	// Canonicalize
	u32 finalParts[32] = {};
	u32 finalPartCount = 0;
	for (u32 partIndex = 0; partIndex < partCount; ++partIndex)
	{
		const PathPart &part = parts[partIndex];
		if ( StrEq(part.str, ".") ) {
			// Do nothing
		} else if ( StrEq(part.str, "..") ) {
			// Remove previous part
			ASSERT(finalPartCount > 0);
			finalPartCount--;
		} else if ( part.len > 0 ) {
			finalParts[finalPartCount++] = partIndex;
		}
	}

	// Copy string back to buffer
	ptr = path;
	for (u32 i = 0; i < finalPartCount; ++i)
	{
		const u32 partIndex = finalParts[i];
		const PathPart &part = parts[partIndex];
		if ( i > 0 || addRootSeparator ) {
			*ptr++ = '/';
		}
		for (u32 c = 0; c < part.len; ++c) {
			*ptr++ = part.str[c];
		}
	}
	*ptr = 0;
}

static void PublishDirectories(Platform &platform)
{
	platform.host.BinDir    = BinDir;
	platform.host.DataDir   = DataDir;
	platform.host.AssetDir  = AssetDir;
	platform.host.ProjectDir = ProjectDir;

	LOG(Info, "Directories:\n");
	LOG(Info, "- BinDir: %s\n", BinDir);
	LOG(Info, "- DataDir: %s\n", DataDir);
	LOG(Info, "- AssetDir: %s\n", AssetDir);
	LOG(Info, "- ProjectDir: %s\n", ProjectDir);
}

static void InitializeDirectoriesFromWorkingDir(Platform &platform, char *workingDir)
{
	StrReplace(workingDir, '\\', '/'); // Make all separators '/'

	char exeDir[MAX_PATH_LENGTH] = {};
	if (platform.host.argc > 0)
	{
		StrReplace(platform.host.argv[0], '\\', '/'); // Make all separators '/'
		const char *exePath = platform.host.argv[0];
		const char *lastSeparator = StrCharR(exePath, '/');
		const u32 length = lastSeparator ? lastSeparator - exePath : 0;
		StrCopyN(exeDir, exePath, length);
	}

	char directory[MAX_PATH_LENGTH] = {};
	if ( !IsAbsolutePath(exeDir) )
	{
		StrCopy(directory, workingDir);
		StrCat(directory, "/");
	}
	StrCat(directory, exeDir);
	CanonicalizePath(directory);

	DataDir = PushString(platform.stringArena, directory);
	BinDir = DataDir;

	StrCat(directory, "/..");
	CanonicalizePath(directory);
	ProjectDir = PushString(platform.stringArena, directory);

	StrCopy(directory, ProjectDir);
	StrCat(directory, "/assets");
	AssetDir = PushString(platform.stringArena, directory);

	PublishDirectories(platform);
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Generic platform events

static void SendPlatformEvent(Platform &platform, PlatformEvent event)
{
	if (platform.eventHead - platform.eventTail < ARRAY_COUNT(platform.events))
	{
		const i32 eventIndex = platform.eventHead % ARRAY_COUNT(platform.events);
		platform.events[eventIndex] = event;

		AtomicIncrement(&platform.eventHead);
	}
	else
	{
		LOG(Warning, "Event %d was lost\n", event.type);
	}
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Input state helpers

static void TransitionInputStatesSinceLastFrame(Platform &platform)
{
	Window &window = platform.window;

	// Transition key states
	for ( u32 i = 0; i < K_COUNT; ++i ) {
		if ( window.keyboard.keys[i] == KEY_STATE_PRESS ) {
			window.keyboard.keys[i] = platform.keyPendingRelease[i] ? KEY_STATE_RELEASE : KEY_STATE_PRESSED;
			platform.keyPendingRelease[i] = false;
		} else if ( window.keyboard.keys[i] == KEY_STATE_RELEASE ) {
			window.keyboard.keys[i] = KEY_STATE_IDLE;
		} else if ( window.keyboard.keys[i] == KEY_STATE_PRESS_REPEAT ) {
			window.keyboard.keys[i] = KEY_STATE_PRESSED;
		}
	}

	// Transition mouse button states
	for ( u32 i = 0; i < MOUSE_BUTTON_COUNT; ++i ) {
		if ( window.mouse.buttons[i] == BUTTON_STATE_PRESS ) {
			window.mouse.buttons[i] = platform.mouseButtonPendingRelease[i] ? BUTTON_STATE_RELEASE : BUTTON_STATE_PRESSED;
			platform.mouseButtonPendingRelease[i] = false;
		} else if ( window.mouse.buttons[i] == BUTTON_STATE_RELEASE ) {
			window.mouse.buttons[i] = BUTTON_STATE_IDLE;
		}
	}

	window.mouse.delta = {0, 0};
	window.mouse.wheel = {0, 0};

	window.chars.charCount = 0;

	// Transition touch states
	for ( u32 i = 0; i < ARRAY_COUNT(window.touches); ++i ) {
		if ( window.touches[i].state == TOUCH_STATE_PRESS ) {
			window.touches[i].state = platform.touchPendingRelease[i] ? TOUCH_STATE_RELEASE : TOUCH_STATE_PRESSED;
			platform.touchPendingRelease[i] = false;
		} else if ( window.touches[i].state == TOUCH_STATE_RELEASE ) {
			window.touches[i].state = TOUCH_STATE_IDLE;
		}
		window.touches[i].dx = 0.0f;
		window.touches[i].dy = 0.0f;
	}
}

static void UpdateKeyModifiers(Window &window)
{
	// Update key modifiers
	window.chars.shift = KeyPressed(window.keyboard, K_SHIFT);
	window.chars.ctrl = KeyPressed(window.keyboard, K_CONTROL);
	window.chars.alt = KeyPressed(window.keyboard, K_ALT);

	for ( u32 i = 0; i < K_COUNT; ++i )
	{
		if ( KeyPressOrRepeat(window.keyboard, (Key)i) )
		{
			char character = 0;

			if ( i >= K_A && i <= K_Z ) {
				character = window.chars.shift ? 'A' + (i - K_A) : 'a' + (i - K_A);
			} else if ( i >= K_0 && i <= K_9 ) {
				character = '0' + (i - K_0);
			} else if ( i == K_SPACE ) {
				character = ' ';
			} else if ( i == K_PERIOD ) {
				character = '.';
			} else if ( i == K_MINUS ) {
				character = window.chars.shift ? '_' : '-';
			}

			if (character)
			{
				window.chars.chars[window.chars.charCount++] = character;
			}
		}
	}
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Platform-specific implementation

#if PLATFORM_WINDOWS
#include "platform_win32.cpp"
#elif PLATFORM_LINUX
#include "platform_linux.cpp"
#elif PLATFORM_ANDROID
#include "platform_android.cpp"
#elif PLATFORM_MACOS
#include "platform_macos.mm"
#else
#error "Unsupported platform"
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////
// Audio

static void UpdateAudio(Platform &platform)
{
	UpdateAudioDevice(platform);
}

static bool InitializeAudio(Platform &platform)
{
	LOG(Info, "Audio system initialization:\n");

	if ( platform.EngineRenderAudio == nullptr )
	{
		LOG(Info, "- EngineRenderAudio not provided, audio system not required\n");
		return true;
	}

	PlatformAudio &audio = platform.audio;

	// Audio configuration
	audio.channelCount = 2;
	audio.bytesPerSample = 2; // 4 in HH
	audio.framesPerSecond = 48000; // A frame is one sample per channel

	// Latency vs. underrun resistance: higher makes dropouts less likely but delays new sounds
	audio.latencyMillis = 66;
	audio.latencyFrames = audio.framesPerSecond * audio.latencyMillis / 1000;

	// Allocate buffer to output samples from the engine
	audio.outputBufferBytes = audio.framesPerSecond * audio.channelCount * audio.bytesPerSample;
	audio.outputSamples = (i16*)AllocateVirtualMemory(audio.outputBufferBytes);

	InitializeAudioDevice(platform);

	return audio.state != AudioStateUninitialized;
}

#if USE_AUDIO_THREAD
static THREAD_FUNCTION(AudioThread) // void *WorkQueueThread(void* arguments)
{
	const ThreadInfo *threadInfo = (const ThreadInfo *)arguments;

	while ( platform.keepRunning )
	{
		if ( platform.audio.state >= AudioStatePlaying )
		{
			UpdateAudio(platform);

			// Let the device pace this loop where it can, instead of a fixed sleep.
			WaitForAudioDevice(platform);
		}
		else
		{
			SleepMillis(10);
		}

		if ( platform.paused )
		{
			platform.audioThreadPaused = true;
			WaitSemaphore( platform.audioThreadPauseSemaphore );
			platform.audioThreadPaused = false;
		}
	}

	SignalSemaphore(platform.audioThreadFinishSemaphore);

	return 0;
}

static bool InitializeAudioThread(PlatformAudio &audio)
{
	if ( audio.state != AudioStateUninitialized )
	{
		if ( !CreateSemaphore( platform.audioThreadFinishSemaphore, 0, 1 ) )
		{
			return false;
		}

		if ( !CreateSemaphore( platform.audioThreadPauseSemaphore, 0, 1 ) )
		{
			return false;
		}

		static const ThreadInfo threadInfo = {
			.globalIndex = THREAD_ID_AUDIO,
		};
		if ( CreateDetachedThread(AudioThread, threadInfo) )
		{
			platform.audioThreadStarted = true;
		}
		else
		{
			audio.state = AudioStateUninitialized;
		}
	}

	return audio.state != AudioStateUninitialized;
}
#endif // USE_AUDIO_THREAD



////////////////////////////////////////////////////////////////////////////////////////////////////
// Work queue abstraction

struct WorkQueueEntry
{
	WorkQueueCallback *callback;
	void *data;
};

struct WorkQueue
{
	Semaphore workSemaphore;
	Semaphore pauseSemaphore;
	Semaphore finishSemaphore;

	volatile_u32 workerPaused[WORK_QUEUE_WORKER_COUNT];

	volatile_i64 head;
	volatile_i64 tail;

	WorkQueueEntry entries[128] = {};
};

static WorkQueue workQueue;

static void WorkQueuePush(WorkQueueEntry entry)
{
	ASSERT(workQueue.head - workQueue.tail < ARRAY_COUNT(workQueue.entries));
	ASSERT(entry.callback);
	ASSERT(entry.data);

	const u32 index = workQueue.head % ARRAY_COUNT(workQueue.entries);
	workQueue.entries[index] = entry;

	FullWriteBarrier();

	AtomicIncrement(&workQueue.head);

	SignalSemaphore(workQueue.workSemaphore);
}

static bool WorkQueueEmpty()
{
	const bool empty = workQueue.head == workQueue.tail;
	return empty;
}

static bool WorkQueueProcess(const ThreadInfo &threadInfo)
{
	bool thereIsPendingWork = false;

	const u64 tail = workQueue.tail;

	if (tail < workQueue.head)
	{
		if ( AtomicSwap(&workQueue.tail, tail, tail+1) )
		{
			FullReadBarrier();

			const u32 workIndex = tail % ARRAY_COUNT(workQueue.entries);
			WorkQueueEntry &entry = workQueue.entries[workIndex];
			entry.callback(threadInfo, entry.data);
		}

		thereIsPendingWork = true;
	}

	return thereIsPendingWork;
}

static THREAD_FUNCTION(WorkQueueThread) // void *WorkQueueThread(void* arguments)
{
	const ThreadInfo *threadInfo = (const ThreadInfo *)arguments;
	const u32 workerIndex = threadInfo->globalIndex - THREAD_ID_WORKER_0;

	while ( platform.keepRunning )
	{
		if ( platform.paused )
		{
			workQueue.workerPaused[workerIndex] = 1;
			WaitSemaphore(workQueue.pauseSemaphore);
			workQueue.workerPaused[workerIndex] = 0;
			continue;
		}

		if ( !WorkQueueProcess(*threadInfo) )
		{
			WaitSemaphore(workQueue.workSemaphore);
		}
	}

	SignalSemaphore(workQueue.finishSemaphore);

	return 0;
}

static bool InitializeWorkQueue(Platform &platform)
{
	static ThreadInfo threadInfos[WORK_QUEUE_WORKER_COUNT];
	constexpr u32 threadCount = ARRAY_COUNT(threadInfos);

	// The work semaphore is signalled once per queued job, and once more per worker when
	// pausing them, so its maximum count has to cover a full queue plus one wake-up each.
	const u32 iniCount = 0;
	const u32 maxCount = (u32)ARRAY_COUNT(workQueue.entries) + threadCount;
	if ( !CreateSemaphore( workQueue.workSemaphore, iniCount, maxCount ) )
	{
		return false;
	}

	if ( !CreateSemaphore( workQueue.pauseSemaphore, iniCount, threadCount ) )
	{
		return false;
	}

	if ( !CreateSemaphore( workQueue.finishSemaphore, iniCount, threadCount ) )
	{
		return false;
	}

	workQueue.head = 0;
	workQueue.tail = 0;

	for (u32 i = 0; i < threadCount; ++i)
	{
		ThreadInfo &threadInfo = threadInfos[i];
		threadInfo.globalIndex = THREAD_ID_WORKER_0 + i;
		if ( !CreateDetachedThread(WorkQueueThread, threadInfo) )
		{
			return false;
		}
	}

	return true;
}



////////////////////////////////////////////////////////////////////////////////////////////////////
// Update thread

static void ProcessPlatformEvents(Platform &platform)
{
	Window &window = platform.window;

	TransitionInputStatesSinceLastFrame(platform);

	while (platform.eventTail < platform.eventHead)
	{
		const i64 uncappedIndex = AtomicPreIncrement(&platform.eventTail);
		const i32 eventIndex = uncappedIndex % ARRAY_COUNT(platform.events);
		const PlatformEvent &event = platform.events[eventIndex];

		switch (event.type)
		{
			case PlatformEventTypeWindowWasCreated:
			{
				platform.EngineWindowInitialize(platform.host);
				platform.windowInitialized = true;
				ShowPlatformWindow(platform.window);
				break;
			};
			case PlatformEventTypeWindowWillDestroy:
			{
				platform.windowInitialized = false;
				platform.EngineWindowCleanup(platform.host);
				CleanupWindow(platform.window);
				break;
			};
			case PlatformEventTypeWindowResize:
			{
				const u16 width = event.windowResize.width;
				const u16 height = event.windowResize.height;
				if ( window.width != width || window.height != height )
				{
					window.width = Max(width, 0);
					window.height = Max(height, 0);
					InvalidateSwapchain();
				}
				break;
			};
			case PlatformEventTypeWindowVisibility:
			{
				window.hidden = event.windowVisibility.hidden;
				break;
			}
			case PlatformEventTypeWindowFocusGained:
			{
				platform.host.hasFocus = true;
				break;
			}
			case PlatformEventTypeWindowFocusLost:
			{
				platform.host.hasFocus = false;

				// Keys and buttons released in another window (Alt+Tab) would stay held here
				for (u32 i = 0; i < K_COUNT; ++i) {
					if (window.keyboard.keys[i] == KEY_STATE_PRESS) {
						platform.keyPendingRelease[i] = true;
					} else if (KeyPressed(window.keyboard, (Key)i)) {
						window.keyboard.keys[i] = KEY_STATE_RELEASE;
					}
				}
				for (u32 i = 0; i < MOUSE_BUTTON_COUNT; ++i) {
					if (window.mouse.buttons[i] == BUTTON_STATE_PRESS) {
						platform.mouseButtonPendingRelease[i] = true;
					} else if (window.mouse.buttons[i] == BUTTON_STATE_PRESSED) {
						window.mouse.buttons[i] = BUTTON_STATE_RELEASE;
					}
				}
				break;
			}
			case PlatformEventTypeKeyPress:
			{
				KeyState &state = window.keyboard.keys[event.keyPress.code];
				bool &pendingRelease = platform.keyPendingRelease[event.keyPress.code];
				const bool press = event.keyPress.state == KEY_STATE_PRESS;
				const bool altEnter = press && event.keyPress.code == K_RETURN && KeyPressed(window.keyboard, K_ALT);
				const bool neverPressed = !press && state == KEY_STATE_IDLE;
				if (!altEnter && !neverPressed) {
					if (event.keyPress.state == KEY_STATE_RELEASE && state == KEY_STATE_PRESS) {
						// The press was not seen by the engine yet: keep it and release next frame
						pendingRelease = true;
					} else if (event.keyPress.state != KEY_STATE_PRESS_REPEAT || state != KEY_STATE_PRESS) {
						state = event.keyPress.state;
						pendingRelease = false;
					}
				}
				break;
			};
			case PlatformEventTypeMouseClick:
			{
				ButtonState &state = window.mouse.buttons[event.mouseClick.button];
				bool &pendingRelease = platform.mouseButtonPendingRelease[event.mouseClick.button];
				if (event.mouseClick.state == BUTTON_STATE_RELEASE && state == BUTTON_STATE_PRESS) {
					// The press was not seen by the engine yet: keep it and release next frame
					pendingRelease = true;
				} else if (event.mouseClick.state != BUTTON_STATE_RELEASE || state != BUTTON_STATE_IDLE) {
					state = event.mouseClick.state;
					pendingRelease = false;
				}
				if (event.mouseClick.button == MOUSE_BUTTON_LEFT)
				{
					window.mouse.click = window.mouse.pos;
				}
				break;
			};
			case PlatformEventTypeMouseMove:
			{
				window.mouse.delta += event.mouseMove.pos - window.mouse.pos;
				window.mouse.pos = event.mouseMove.pos;
				break;
			};
			case PlatformEventTypeMouseWheel:
			{
				window.mouse.wheel += event.mouseWheel.delta;
				break;
			};
			case PlatformEventTypeTouch:
			{
				Touch &touch = window.touches[event.touch.index];
				bool &pendingRelease = platform.touchPendingRelease[event.touch.index];
				if (event.touch.state == TOUCH_STATE_PRESS)
				{
					touch.x0 = event.touch.x;
					touch.y0 = event.touch.y;
					touch.state = TOUCH_STATE_PRESS;
					pendingRelease = false;
				}
				else
				{
					touch.dx += event.touch.x - touch.x;
					touch.dy += event.touch.y - touch.y;
				}
				if (event.touch.state == TOUCH_STATE_RELEASE)
				{
					if (touch.state == TOUCH_STATE_PRESS) {
						// The press was not seen by the engine yet: keep it and release next frame
						pendingRelease = true;
					} else {
						touch.state = TOUCH_STATE_RELEASE;
					}
				}
				touch.x = event.touch.x;
				touch.y = event.touch.y;
				break;
			};
			case PlatformEventTypeCount: break;
		}
	}

	UpdateKeyModifiers(window);
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Steam

#define USE_STEAM ( PLATFORM_WINDOWS || PLATFORM_LINUX ) // TODO: Support macOS in the future

#if USE_STEAM

#if PLATFORM_WINDOWS
static const char *steamLibFilename = "steam_api64.dll";
#else
static const char *steamLibFilename = "libsteam_api.so";
#endif

typedef int SteamAPI_InitFlat_t(char *outErrMsg);
typedef void SteamAPI_RunCallbacks_t();
typedef void SteamAPI_Shutdown_t();

struct PlatformSteam
{
	DynamicLibrary lib;
	SteamAPI_RunCallbacks_t *RunCallbacks;
	SteamAPI_Shutdown_t *Shutdown;
	bool initialized;
};

static PlatformSteam steam = {};

static void CleanupSteam()
{
	if ( steam.initialized )
	{
		steam.Shutdown();
	}
	if ( steam.lib )
	{
		CloseLibrary(steam.lib);
	}
	steam = {};
}

static bool InitializeSteam()
{
	LOG(Info, "Steam initialization:\n");

	steam.lib = OpenLibrary(steamLibFilename);
	if ( !steam.lib )
	{
		LOG(Warning, "- %s not found, running without Steam\n", steamLibFilename);
		return false;
	}

	LOG(Info, "- Loaded %s successfully\n", steamLibFilename);

	SteamAPI_InitFlat_t *InitFlat = (SteamAPI_InitFlat_t *)LoadSymbol(steam.lib, "SteamAPI_InitFlat");
	steam.RunCallbacks = (SteamAPI_RunCallbacks_t *)LoadSymbol(steam.lib, "SteamAPI_RunCallbacks");
	steam.Shutdown = (SteamAPI_Shutdown_t *)LoadSymbol(steam.lib, "SteamAPI_Shutdown");
	if ( !InitFlat || !steam.RunCallbacks || !steam.Shutdown )
	{
		LOG(Warning, "- Missing symbols in %s (needs Steamworks SDK 1.58 or newer)\n", steamLibFilename);
		CleanupSteam();
		return false;
	}

	char errMsg[1024] = {};
	const int result = InitFlat(errMsg);
	if ( result != 0 )
	{
		LOG(Warning, "- SteamAPI_InitFlat failed (%d): %s\n", result, errMsg);
		CleanupSteam();
		return false;
	}

	steam.initialized = true;
	LOG(Info, "- Initialized successfully!\n");
	return true;
}

static void UpdateSteam()
{
	if ( steam.initialized )
	{
		steam.RunCallbacks();
	}
}

#endif // USE_STEAM

static void CheckEngineHotReload(Platform &platform);

// Runs a whole frame iteration: event processing, update and render. It is
// called by the update thread normally, and by the main thread while it is
// blocked in a modal size/move loop. The render lock makes both exclusive,
// including their access to the event queue, window state and frame arena.
static bool UpdateAndRender(Platform &platform)
{
#if USE_UPDATE_THREAD
	MutexScope renderScope(platform.renderLock);
#endif

	ResetArena(platform.frameArena);

	ProcessPlatformEvents(platform);

	UpdateGamepad(platform);
	UpdateFileWatcher(platform);
#if USE_STEAM
	UpdateSteam();
#endif

	if ( platform.windowInitialized )
	{
		platform.EngineFrame(platform.host);

#if PLATFORM_ANDROID
		AndroidFrameRendered(); // Dismisses the splash screen after the first frame
#endif

		platform.window.flags = 0;
		platform.host.fileChangesDetected = false;
	}

#if USE_ENGINE_HOT_RELOAD
	CheckEngineHotReload(platform);
#endif

	return platform.windowInitialized && !platform.window.hidden;
}

#if USE_UPDATE_THREAD

static THREAD_FUNCTION(UpdateThread) // void *WorkQueueThread(void* arguments)
{
	const ThreadInfo *threadInfo = (const ThreadInfo *)arguments;

	Clock lastClock = GetClock();

	while ( platform.keepRunning )
	{
		if ( platform.inSizeMove )
		{
			// The main thread drives update and render during modal size/move loops
			Nap();
		}
		else if ( !UpdateAndRender(platform) )
		{
			SleepSeconds(HIDDEN_FRAME_SECONDS);
		}
	}

	SignalSemaphore(platform.updateThreadFinishSemaphore);

	return 0;
}

static bool InitializeUpdateThread(Platform &platform)
{
	bool ok = true;

	if ( !CreateSemaphore( platform.updateThreadFinishSemaphore, 0, 1 ) )
	{
		return false;
	}

	static const ThreadInfo threadInfo = {
		.globalIndex = THREAD_ID_UPDATE,
	};
	if ( !CreateDetachedThread(UpdateThread, threadInfo) )
	{
		ok = false;
	}

	return ok;
}

#endif // USE_UPDATE_THREAD



////////////////////////////////////////////////////////////////////////////////////////////////////
// Platform

static bool InitializeArenas(Platform &platform)
{
	platform.stringMemorySize = KB(16);
	platform.dataMemorySize = MB(64);
	platform.globalMemorySize = MB(64);
	platform.frameMemorySize = MB(16);

	byte *globalMemory = (byte*)AllocateVirtualMemory(platform.globalMemorySize);
	platform.globalArena = MakeArena(globalMemory, platform.globalMemorySize, "Global arena");

	byte *frameMemory = (byte*)AllocateVirtualMemory(platform.frameMemorySize);
	platform.frameArena = MakeArena(frameMemory, platform.frameMemorySize, "Frame arena");

	byte *stringMemory = (byte*)AllocateVirtualMemory(platform.stringMemorySize);
	platform.stringArena = MakeArena(stringMemory, platform.stringMemorySize, "String arena");
	platform.stringInterning = StringInterningCreate(&platform.stringArena);

	byte *dataMemory = (byte*)AllocateVirtualMemory(platform.dataMemorySize);
	platform.dataArena = MakeArena(dataMemory, platform.dataMemorySize, "Data arena");

	platform.host.stringInterning = &platform.stringInterning;
	platform.host.globalArena = &platform.globalArena;
	platform.host.stringArena = &platform.stringArena;
	platform.host.frameArena = &platform.frameArena;
	platform.host.dataArena = &platform.dataArena;

	return true;
}

static void PlatformQuit()
{
	platform.keepRunning = false;
	PlatformWakeMainThread();
}

// Does nothing on desktop
static void PlatformMinimize()
{
#if PLATFORM_ANDROID
	AndroidMoveTaskToBack();
#endif
}

static void ReleaseScratchArena(u32 index)
{
	u32 oldValue, newValue;
	do
	{
		oldValue = platform.scratchArenaLockMask;
		newValue = oldValue & ~(1<<index);
	}
	while (!AtomicSwap(&platform.scratchArenaLockMask, oldValue, newValue));
}

static u32 AcquireScratchArena(Arena &outArena, u32 minSize)
{
	u32 rejectedMask = 0; // Slots already found too small in this call; skip them on retry.
	for (u32 i = 0; i < MAX_SCRATCH_ARENAS; ++i)
	{
		const u32 oldValue = platform.scratchArenaLockMask;
		const u32 index = FBZ(oldValue | rejectedMask);
		ASSERT(index < MAX_SCRATCH_ARENAS);

		const u32 newValue = oldValue | (1<<index);
		if (AtomicSwap(&platform.scratchArenaLockMask, oldValue, newValue))
		{
			Arena &arena = platform.scratchArenas[index];

			if (arena.base && arena.size < minSize)
			{
				// Too small; release it and keep looking rather than growing (and leaking) it.
				ReleaseScratchArena(index);
				rejectedMask |= (1<<index);
				continue;
			}

			if (!arena.base)
			{
				arena.base = (byte*)AllocateVirtualMemory(minSize);
				arena.size = minSize;
			}
			outArena = arena;
			outArena.used = 0;
			return index;
		}
	}
	INVALID_CODE_PATH();
	return U32_MAX;
}

static FilePath sEngineLibPath = {};
static FilePath sEngineTmpLibPath = {};

#define LOAD_ENGINE_SYMBOL(name, type) \
	platform.name = (type) LoadSymbol(platform.engineLib, #name); \
	if( !platform.name ) { \
		LOG(Error, "- Couldn't load symbol: " #name "\n"); \
		return false; \
	} \
	LOG(Info, "- Symbol loaded: " #name "\n")

#define LOAD_ENGINE_SYMBOL_OPTIONAL(name, type) \
	platform.name = (type) LoadSymbol(platform.engineLib, #name); \
	if( !platform.name ) { LOG(Warning, "- Couldn't load optional symbol: " #name "\n"); } \
	else { LOG(Info, "- Symbol loaded: " #name "\n"); }

static bool LoadEngineDLL(Platform &platform)
{
	LOG(Info, "Loading engine DLL:\n");

#if USE_ENGINE_HOT_RELOAD
	sEngineLibPath = MakePath(BinDir, engineLibFilename);
	sEngineTmpLibPath = MakePath(BinDir, engineLibTmpFilename);

	if (!CopyFile(sEngineLibPath.str, sEngineTmpLibPath.str)) {
		LOG(Warning, "- Couldn't copy from %s to %s\n", engineLibFilename, engineLibTmpFilename);
	}

	platform.engineLib = OpenLibrary(sEngineTmpLibPath.str);
#else
	// A bare name makes the dynamic linker search the APK's native library directory.
	// Libraries on external storage (BinDir) cannot be loaded: it is mounted noexec.
	platform.engineLib = OpenLibrary(engineLibFilename);
#endif
	if ( !platform.engineLib ) {
		LOG(Error, "- Couldn't load %s\n", engineLibTmpFilename);
		return false;
	}

	LOG(Info, "- Loaded %s successfully\n", engineLibTmpFilename);

	// Engine interface exposed to platform

	LOAD_ENGINE_SYMBOL(EngineModuleLoaded,      void (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineModuleUnloading,   void (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineInitializeSystems, bool (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineFrame,             void (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineCleanupSystems,    void (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineWindowInitialize,  bool (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineWindowCleanup,     void (*)(Host &));
	LOAD_ENGINE_SYMBOL(EngineGetStateSignature, u32 (*)());

	const u32 stateSignature = platform.EngineGetStateSignature();
	if ( !platform.engineStateSignatureInitialized )
	{
		platform.engineStateSignature = stateSignature;
		platform.engineStateSignatureInitialized = true;
	}
	else if ( stateSignature != platform.engineStateSignature )
	{
		LOG(Error, "- Engine state layout changed (0x%x -> 0x%x)\n", platform.engineStateSignature, stateSignature);
		LOG(Error, "- The retained engine state cannot be reused by this module. Restart the engine.\n");
		return false;
	}

	// The engine is allowed to ship without audio
	LOAD_ENGINE_SYMBOL_OPTIONAL(EngineRenderAudio,    void (*)(Host &, AudioBuffer &));

	// Platform interface exposed to engine
	platform.host.platformAPI.PlatformQuit        = PlatformQuit;
	platform.host.platformAPI.PlatformMinimize    = PlatformMinimize;
	platform.host.platformAPI.SetWindowTitle      = SetWindowTitle;
	platform.host.platformAPI.AcquireScratchArena = AcquireScratchArena;
	platform.host.platformAPI.ReleaseScratchArena = ReleaseScratchArena;

	platform.EngineModuleLoaded(platform.host);

	return true;
}

#undef LOAD_ENGINE_SYMBOL
#undef LOAD_ENGINE_SYMBOL_OPTIONAL

static void UnloadEngineDLL(Platform &platform)
{
	if (platform.engineLib)
	{
		platform.EngineModuleUnloading(platform.host);
		CloseLibrary(platform.engineLib);
		platform.engineLib = 0;
	}
}

static void PauseThreads(Platform &platform)
{
	// Make sure we start from a non-paused state
#if USE_AUDIO_THREAD
	platform.audioThreadPaused = false;
#endif
	for (u32 i = 0; i < WORK_QUEUE_WORKER_COUNT; ++i)
	{
		workQueue.workerPaused[i] = 0;
	}


	platform.paused = true;

#if USE_AUDIO_THREAD
	while ( platform.audioThreadStarted && !platform.audioThreadPaused && platform.keepRunning )
	{
		Nap();
	}
#endif

	// Wake up threads blocked waiting for work...
	for (u32 i = 0; i < WORK_QUEUE_WORKER_COUNT; ++i)
	{
		SignalSemaphore(workQueue.workSemaphore);
	}

	// And wait until all of them are paused
	for (u32 i = 0; i < WORK_QUEUE_WORKER_COUNT; ++i)
	{
		while ( !workQueue.workerPaused[i] && platform.keepRunning )
		{
			Nap();
		}
	}
}

static void ResumeThreads(Platform &platform)
{
	platform.paused = false;

	for (u32 i = 0; i < WORK_QUEUE_WORKER_COUNT; ++i)
	{
		SignalSemaphore(workQueue.pauseSemaphore);
	}

#if USE_AUDIO_THREAD
	if ( platform.audioThreadStarted )
	{
		SignalSemaphore(platform.audioThreadPauseSemaphore);
	}
#endif

	// Don't wait for thread's paused flags to become false again
}

static void CheckEngineHotReload(Platform &platform)
{
	static Clock lastClock = GetClock();
	const Clock currentClock = GetClock();
	const f32 secondsSinceLastCheck = GetSecondsElapsed(lastClock, currentClock);

	if ( secondsSinceLastCheck > 0.1f )
	{
		lastClock = currentClock;

		u64 timestampBase = 0;
		u64 timestampCopy = 0;
		const bool success1 = GetFileLastWriteTimestamp(sEngineLibPath.str, timestampBase);
		const bool success2 = GetFileLastWriteTimestamp(sEngineTmpLibPath.str, timestampCopy);
		const bool someError = !success1 || !success2;

		// In case of error recovering the timestamp, we reload
		if (someError || timestampBase > timestampCopy)
		{
			LOG(Info, "Engine DLL was updated. Reloading...\n");
			PauseThreads(platform);
			UnloadEngineDLL(platform);
			const bool reloaded = LoadEngineDLL(platform);

			if ( !reloaded )
			{
				// The previous module is already gone and the new one is unusable
				LOG(Error, "Engine hot reload failed. Quitting.\n");
				PlatformQuit();
			}

			// Resumed last, so threads waking up from the pause observe the quit request
			// before they can call into a module that failed to load.
			ResumeThreads(platform);
		}
	}
}

static bool Run(Platform &platform)
{
	if ( !CreateMutex( platform.renderLock ) )
	{
		return false;
	}

#if USE_STEAM
	InitializeSteam();
#endif

	if ( !InitializeWindow(platform.window) )
	{
		return false;
	}

	platform.host.window = &platform.window;
	platform.host.gamepad = &platform.gamepad;
	platform.host.hasFocus = true;

#if PLATFORM_LINUX
	const PlatformEvent event = { .type = PlatformEventTypeWindowWasCreated };
	SendPlatformEvent(platform, event);
#endif

	if ( !InitializeGamepad(platform) )
	{
		// Do nothing
	}

	if ( !WatchDirectory(platform, AssetDir, false) )
	{
		LOG(Warning, "WatchDirectory failed for AssetDir\n");
	}
	const FilePath shaderSourceDir = MakePath(ProjectDir, "code/shaders");
	if ( !WatchDirectory(platform, shaderSourceDir.str, false) )
	{
		LOG(Warning, "WatchDirectory failed for shader source directory\n");
	}

	if ( !InitializeAudio(platform) )
	{
		LOG(Error, "InitializeAudio failed!\n");
		//return false; // Allow running without audio
	}

	if ( !InitializeWorkQueue(platform) )
	{
		return false;
	}

	if ( !platform.EngineInitializeSystems(platform.host) )
	{
		return false;
	}

#if USE_AUDIO_THREAD
	if ( !InitializeAudioThread(platform.audio) )
	{
		LOG(Error, "InitializeAudioThread failed!\n");
		//return false; // Allow running without audio
	}
#endif // USE_AUDIO_THREAD

	platform.host.hasAudioOutput = platform.audio.state != AudioStateUninitialized;

#if USE_UPDATE_THREAD
	if ( !InitializeUpdateThread(platform) )
	{
		return false;
	}
#endif // USE_UPDATE_THREAD

	const Clock firstFrameClock = GetClock();

	while ( platform.keepRunning )
	{
		PlatformUpdateEventLoop(platform);

#if !USE_UPDATE_THREAD
		if ( !UpdateAndRender(platform) )
		{
			SleepSeconds(HIDDEN_FRAME_SECONDS);
		}
#endif // !USE_UPDATE_THREAD

#if !USE_AUDIO_THREAD
		if ( platform.audio.state >= AudioStatePlaying )
		{
			UpdateAudio(platform);
		}
#endif // USE_AUDIO_THREAD
	}

	for (u32 i = 0; i < WORK_QUEUE_WORKER_COUNT; ++i) {
		SignalSemaphore(workQueue.workSemaphore);
		SignalSemaphore(workQueue.pauseSemaphore);
	}
	for (u32 i = 0; i < WORK_QUEUE_WORKER_COUNT; ++i) {
		WaitSemaphore(workQueue.finishSemaphore);
	}

#if USE_UPDATE_THREAD
	WaitSemaphore(platform.updateThreadFinishSemaphore);
#endif
#if USE_AUDIO_THREAD
	if ( platform.audioThreadStarted )
	{
		WaitSemaphore(platform.audioThreadFinishSemaphore);
	}
#endif

	if ( platform.windowInitialized )
	{
		platform.EngineWindowCleanup(platform.host);
	}

	platform.EngineCleanupSystems(platform.host);
#if USE_STEAM
	CleanupSteam();
#endif
	// TODO: Cleanup window and audio

	return false;
}


static int Main( int argc, char **argv )
{
	// Input args
	platform.host.argc = argc;
	platform.host.argv = argv;

	InitializeArenas(platform);

	InitializeDirectories(platform);

	GetGraphicsAPI(&platform.host.graphicsAPI);
	SetGraphicsStringInterning(&platform.stringInterning);

	platform.paused = false;
	platform.keepRunning = true;

	if ( LoadEngineDLL(platform) )
	{
		if ( platform.keepRunning )
		{
			Run(platform);
		}

		UnloadEngineDLL(platform);
	}

	return platform.host.exitCode;
}


#include "ilu_gfx_vulkan.cpp"

