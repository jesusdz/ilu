#include "ilu.h"

#if USE_UI

#define STB_RECT_PACK_IMPLEMENTATION
#include "libs/stb/stb_rect_pack.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "libs/stb/stb_truetype.h"

#endif // #if USE_UI

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR // Only stbi_load_from_memory (LDR) is used, never stbi_loadf (HDR) - this also drops stb_image.h's own <math.h> include, only needed by the linear/HDR path.
#define STBI_NO_HDR
#include "libs/stb/stb_image.h"

#define ILU_GFX_FUNCTION_POINTERS
#define ILU_GFX_HANDLES_AS_RESOURCES
#include "ilu_gfx.h"

#define PLATFORM_API
#include "platform.h"

#if USE_UI
#include "ilu_ui.h"
#endif

#define ILU_PROFILE_GPU
#include "ilu_profile.h"

#include "ilu_id.h"


// C/HLSL shared types and bindings
#include "shaders/types.hlsl"
#include "shaders/bindings.hlsl"


#include "engine.h"

#if USE_EDITOR
#include "ilu_gizmo.h"
#include "editor.h"
#endif


#if USE_DATA_BUILD
static constexpr bool sLoadShadersFromText = true;
#else
static constexpr bool sLoadShadersFromText = false;
#endif

constexpr u32 ART_WIDTH = 320;
constexpr u32 ART_HEIGHT = 180;
constexpr u32 SCENE_WIDTH = 320;
constexpr u32 SCENE_HEIGHT = 180;


// Access to singletons
inline Host &GetHost() { return *sHost; }
inline Window &GetWindow() { return *sHost->window; }
inline Engine &GetEngine() { return *sHost->engine; }
inline Game &GetGame() { return sHost->engine->game; }
#if USE_EDITOR
inline Editor &GetEditor() { return *sHost->editor; }
#endif // USE_EDITOR



static const char * InternString(const char *str)
{
	const char *intern = MakeStringIntern(sHost->stringInterning, str);
	return intern;
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Dynamic library interface

#if PLATFORM_WINDOWS
#define ENGINE_API extern "C" __declspec(dllexport)
#else
#define ENGINE_API extern "C"
#endif

// Bumped by hand whenever the layout of the retained engine state changes in a way its size
// does not capture, for instance reordering fields that happen to have the same size.
#define ENGINE_STATE_VERSION 5

// Signature to let the platform know if the memory layout of engine data changed
ENGINE_API u32 OnPlatformGetStateSignature()
{
	const u32 layout[] = {
		ENGINE_STATE_VERSION,
		sizeof(Engine),
		sizeof(Graphics),
		sizeof(Scene),
		sizeof(Audio),
		sizeof(Game),
		sizeof(Script),
#if USE_UI
		sizeof(UI),
#endif
#if USE_EDITOR
		sizeof(Editor),
#endif
	};

	const u32 signature = HashFNV(layout, sizeof(layout));
	return signature;
}

ENGINE_API void OnPlatformLoadEngine(Host &host)
{
	SetHost(host);
	SetGraphicsAPI(&host.graphicsAPI);
	PROFILE_INIT();

	const bool firstLoad = ( host.engine == nullptr );

	if ( firstLoad )
	{
		host.engine = PushZeroStruct(GlobalArena, Engine);
		Engine &engine = GetEngine();

		// The ID pool lives in the retained engine state, so it is only reset once
		InitializeIDPool();

		engine.scriptData.arena = PushSubArena(GlobalArena, SCRIPT_DATA_MEMORY, "Script component data");
		engine.cellChunks.arena = PushSubArena(GlobalArena, CELL_CHUNK_MEMORY, "Cell chunks");
		engine.propertyArena = PushSubArena(GlobalArena, PROPERTY_POOL_MEMORY, "Property pool");
		engine.propertyPool.arena = &engine.propertyArena;
		engine.descArena = PushSubArena(GlobalArena, DESC_POOL_MEMORY, "Descriptor pools");
		engine.entityDescPool.arena = &engine.descArena;
		engine.componentDescPool.arena = &engine.descArena;

#if USE_DATA_BUILD
		bool buildAssets = false;
		bool exitAfterBuild = false;
		for ( u32 i = 0; i < host.argc; ++i ) {
			if ( StrEq(host.argv[i], "--build-assets") ) {
				buildAssets = true;
				exitAfterBuild = true;
			}
		}

		// Shaders
		const FilePath binaryShadersFilepath = MakePath(DataDir, "shaders.dat");
		if ( buildAssets || !ExistsFile(binaryShadersFilepath.str) ) {
			BuildShaders(engine, binaryShadersFilepath.str);
		}

		// Scene
		if ( buildAssets ) {
			const FilePath descriptorsFilepath = MakePath(AssetDir, "assets.txt");
			const FilePath binarySceneFilepath = MakePath(DataDir, "assets.dat");
			BuildAssetsFromTxt(engine, descriptorsFilepath.str, binarySceneFilepath.str);
			if (exitAfterBuild) {
				PlatformQuit();
			}
		}
#endif // USE_DATA_BUILD

#if USE_EDITOR
		host.editor = PushZeroStruct(GlobalArena, Editor);
#endif // USE_EDITOR
	}

	Engine &engine = GetEngine();
	RegisterScripts(engine);

	if ( !firstLoad )
	{
#if USE_UI
		UI_ResetStyle(engine.ui);
#endif

		PROFILE_GPU_INIT(gpu);
	}

}

ENGINE_API void OnPlatformUnloadEngine(Host &host)
{
	if ( IsValidGraphicsDevice(gpu) )
	{
		WaitDeviceIdle(gpu);
		PROFILE_GPU_CLEANUP(gpu);
	}
}

ENGINE_API bool OnPlatformInit(Host &host)
{
	Engine &engine = GetEngine();

	Game &game = engine.game;

#if USE_EDITOR
	CompileModifiedShaders();
	engine.settings.hotReload = true;
#endif

	// Initialize graphics
	if ( !InitializeGraphicsDriver(gpu, GlobalArena) )
	{
		// TODO: Actually we could throw a system error and exit...
		LOG(Error, "InitializeGraphicsDriver failed!\n");
		return false;
	}

	// Initialize audio system
	if ( !InitializeAudio(engine.audio, GlobalArena) )
	{
		LOG(Error, "InitializeAudio failed!\n");
		return false;
	}

	return true;
}

ENGINE_API bool OnPlatformWindowInit(Host &host)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	if ( !InitializeGraphicsSurface(gpu, *host.window) )
	{
		// TODO: Actually we could throw a system error and exit...
		LOG(Error, "InitializeGraphicsSurface failed!\n");
		return false;
	}

	if ( gfx.deviceInitialized )
	{
		// TODO: Check the current device still supports the new surface
	}
	else
	{
		if (!sLoadShadersFromText) {
			LoadShadersFromBin(engine);
		}

		if ( !InitializeGraphics(engine, GlobalArena) )
		{
			// TODO: Actually we could throw a system error and exit...
			LOG(Error, "InitializeGraphics failed!\n");
			return false;
		}

		InitializeScene(engine);

#if USE_EDITOR
		EditorInitialize(engine);
#else
		const FilePath assetsFilepath = MakePath(DataDir, "assets.dat");
		LoadSceneFromBin(engine, assetsFilepath.str);
		GameStart(engine);
#endif
	}

	return true;
}

// Frame durations, not clock readings, are kept: an outlier is handed out as is and left out
// of the history, and with clock readings its time would be counted again in the average
static void SmoothDeltaSeconds(f32 &deltaSeconds)
{
	constexpr u32 FRAME_TIME_HISTORY_COUNT = 32;
	constexpr u32 FRAME_TIME_MAX_OUTLIERS = 8;
	static f32 history[FRAME_TIME_HISTORY_COUNT] = {};
	static f32 sum = 0.0f;
	static u32 next = 0;
	static u32 outlierCount = 0;

	const f32 average = sum / FRAME_TIME_HISTORY_COUNT;
	const bool outlier = Abs(deltaSeconds - average) > Max(0.25f * average, 0.0005f);

	// Missed vblanks, stalls and the catch-up frames after them keep their own duration
	if ( sum > 0.0f && outlier && ++outlierCount <= FRAME_TIME_MAX_OUTLIERS ) {
		return;
	}

	if ( outlier )
	{
		// So many in a row is a new frame rate, not an outlier
		outlierCount = 0;

		for (u32 i = 0; i < FRAME_TIME_HISTORY_COUNT; ++i) {
			history[i] = deltaSeconds;
		}
		sum = FRAME_TIME_HISTORY_COUNT * deltaSeconds;
	}
	else
	{
		sum += deltaSeconds - history[next]; // new - oldest
		history[next] = deltaSeconds;
		next = (next + 1) % FRAME_TIME_HISTORY_COUNT;
	}

	deltaSeconds = sum / FRAME_TIME_HISTORY_COUNT;
}

static void GraphicsApplyChanges(Engine &engine, const Host &host)
{
	Graphics &gfx = engine.gfx;

	if ( !gfx.deviceInitialized )
	{
		return;
	}

#if USE_EDITOR
	if (engine.settings.hotReload && host.fileChangesDetected)
	{
		if ( CompileModifiedShaders() )
		{
			// NOTE(jesus): Recompiling all pipelines here even if likely only a shader was recompiled :-S
			WaitDeviceIdle(gpu);
			Scratch scratch;
			RecompilePipelines(engine, scratch.arena);
		}

		RecreateModifiedTextures(engine);
	}
#endif

	if ( !IsValidSwapchain(gpu) )
	{
		WaitIdleAndResetStaging(gfx);
		DestroyRenderTargets(gfx, gfx.renderTargets);
		if ( host.window->width != 0 && host.window->height != 0 )
		{
			RecreateSwapchain(gpu, *host.window);

			char debugName[16];
			for (u32 i = 0; i < GetSwapchainImageCount(gpu); ++i) {
				SPrintf(debugName, "swapchain_%u", i);
				SetObjectNameImage(gpu, GetSwapchainImage(gpu, i), debugName);
			}
		}
	}

	const bool targetsExist = gfx.renderTargets.sceneSize.x != 0;
	const bool targetsAreForGame = !gfx.renderTargets.scaleSceneToDisplay;
	const bool gameIsActive = engine.game.runState != GameStateStopped;
	if ( IsValidSwapchain(gpu) && (!targetsExist || targetsAreForGame != gameIsActive) )
	{
		if ( targetsExist )
		{
			WaitIdleAndResetStaging(gfx);
			DestroyRenderTargets(gfx, gfx.renderTargets);
		}

		if ( gameIsActive ) {
			CreateRenderTargets(gfx, SCENE_WIDTH, SCENE_HEIGHT);
		} else {
			CreateRenderTargets(gfx);
		}
	}
}

ENGINE_API void OnPlatformUpdate(Host &host)
{
	PROFILE_THREAD("UpdateAndRender");
	PROFILE_FRAME();
	PROFILE_BLOCK(Update);

	Engine &engine = GetEngine();

	GameApplyStop(engine);
	SceneApplyChanges(engine);
	GraphicsApplyChanges(engine, host);
	GameApplyStart(engine);

#if USE_UI
	UI &ui = engine.ui;
	const Window &window = GetWindow();

	UI_SetInputState(ui, window.keyboard, window.mouse, window.chars);
	UI_SetViewportSize(ui, uint2{window.width, window.height});
	UI_BeginFrame(ui);
#endif

#if USE_EDITOR
	EditorUpdate(engine);
#endif

	GameLoop(engine, host);

#if USE_UI
	UI_EndFrame(ui);
#endif

	// The audio pools are missing on purpose, CompactAudio runs on the mixing thread.
	CompactRooms(engine.scene);
	CompactEntities(engine.scene);
	CompactSprites(engine.scene);
	CompactParticleEffects(engine.scene);
	CompactPrefabs(engine.scene);
	CompactMaterials(engine.gfx);
	CompactTextures(engine.gfx);

	PrepareScene(engine);
}

ENGINE_API void OnPlatformRenderGraphics(Host &host)
{
	PROFILE_BLOCK(RenderGraphics);

	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	if ( gfx.deviceInitialized && IsValidSwapchain(gpu) )
	{
		RenderGraphics(engine);
	}

	static Clock lastClock = GetClock();
	const Clock currentClock = GetClock();
	gfx.deltaSeconds = GetSecondsElapsed(lastClock, currentClock);
	lastClock = currentClock;

	SmoothDeltaSeconds(gfx.deltaSeconds);
	gfx.deltaSeconds = Min(gfx.deltaSeconds, MAX_FRAME_SECONDS);
}

ENGINE_API void OnPlatformPreRenderAudio(Host &host)
{
	PROFILE_THREAD("Audio");
	PROFILE_FLUSH();
	PROFILE_BLOCK(PreRenderAudio);
	Engine &engine = GetEngine();
	PreRenderAudio(engine.audio);
}

ENGINE_API void OnPlatformRenderAudio(Host &host, AudioBuffer &audioBuffer)
{
	PROFILE_FLUSH();
	PROFILE_BLOCK(RenderAudio);
	Engine &engine = GetEngine();
	RenderAudio(engine, audioBuffer);
}

ENGINE_API void OnPlatformWindowCleanup(Host &host)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	WaitIdleAndResetStaging(gfx);
	DestroyRenderTargets(gfx, gfx.renderTargets);
	DestroySwapchain(gpu);
	CleanupGraphicsSurface(gpu);
}

ENGINE_API void OnPlatformCleanup(Host &host)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;
	Game &game = engine.game;

	WaitIdleAndResetStaging(gfx);

#if USE_UI
	UI_Cleanup(engine.ui);
#endif

	CleanupGraphics(gfx);
}


////////////////////////////////////////////////////////////////////////////////////////////////////
// Implementations (unity build)

// Single-header libraries
#define PLATFORM_API_IMPLEMENTATION
#include "platform.h"

#define ILU_PROFILE_IMPLEMENTATION
#include "ilu_profile.h"

#define ILU_ID_POOL GetEngine().idPool
#define ILU_ID_IMPLEMENTATION
#include "ilu_id.h"

#include "libs/ibxm/ibxm.c"

// Engine modules
#include "graphics.cpp"
#include "scene.cpp"
#include "script.cpp"
#include "render.cpp"
#include "data.cpp"
#include "audio.cpp"
#include "properties.cpp"

// Game
#include "game_loop.cpp"
#include "game_api.cpp"
#include "game.cpp"

// Generated reflection data: after the types it describes (game.cpp too) and the PropertyOps_*
// tables in properties.cpp that REFLEX_OPS points to
#define REFLEX_GENERATED_IMPLEMENTATION
#include "reflex.generated.h"

#if USE_EDITOR
#include "editor.cpp"
#endif

#ifdef VK_VERSION_1_0
#error "The engine must not include Vulkan headers"
#endif
