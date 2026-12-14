#include "ilu.h"

#define STB_RECT_PACK_IMPLEMENTATION
#include "libs/stb/stb_rect_pack.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "libs/stb/stb_truetype.h"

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

#include "ilu_font.h"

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
#define ENGINE_STATE_VERSION 9

// Signature to let the platform know if the memory layout of engine data changed
ENGINE_API u32 EngineGetStateSignature()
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

static void EngineStartup(Host &host)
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
	engine.localization.arena = PushSubArena(GlobalArena, KB(128), "Strings");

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

ENGINE_API void EngineModuleLoaded(Host &host)
{
	SetHost(host);
	SetGraphicsAPI(&host.graphicsAPI);
	PROFILE_INIT();

	const bool firstLoad = ( host.engine == nullptr );
	if ( firstLoad )
	{
		EngineStartup(host);
	}

	Engine &engine = GetEngine();

	RegisterScripts(engine);

	// A rebuild can add or reorder StringId
	engine.localization.needsReload = true;

	if ( !firstLoad )
	{
		engine.time.lastClock = GetClock();

#if USE_UI
		UI_ResetStyle(engine.ui);
#endif
		PROFILE_GPU_INIT(gpu);
	}
}

ENGINE_API void EngineModuleUnloading(Host &host)
{
	if ( IsValidGraphicsDevice(gpu) )
	{
		WaitDeviceIdle(gpu);
		PROFILE_GPU_CLEANUP(gpu);
	}
}

ENGINE_API bool EngineInitializeSystems(Host &host)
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

ENGINE_API bool EngineWindowInitialize(Host &host)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	if ( !InitializeGraphicsSurface(gpu, *host.window) )
	{
		// TODO: Actually we could throw a system error and exit...
		LOG(Error, "InitializeGraphicsSurface failed!\n");
		return false;
	}

	if ( !gfx.deviceInitialized )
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
static void UpdateFrameTime(FrameTime &time)
{
	const Clock currentClock = GetClock();

	if ( time.totalSeconds == 0.0f )
	{
		time.lastClock = currentClock;
		time.deltaSeconds = DEFAULT_FRAME_SECONDS;
		time.totalSeconds = DEFAULT_FRAME_SECONDS;
		return;
	}

	f32 deltaSeconds = GetSecondsElapsed(time.lastClock, currentClock);
	time.lastClock = currentClock;

	const f32 average = time.historySum / FRAME_TIME_HISTORY_COUNT;
	const bool outlier = Abs(deltaSeconds - average) > Max(0.25f * average, 0.0005f);

	// Missed vblanks, stalls and the catch-up frames after them keep their own duration
	const bool keepOutlier = time.historySum > 0.0f && outlier && ++time.outlierCount <= FRAME_TIME_MAX_OUTLIERS;

	if ( !keepOutlier )
	{
		if ( outlier )
		{
			// So many in a row is a new frame rate, not an outlier
			time.outlierCount = 0;

			for (u32 i = 0; i < FRAME_TIME_HISTORY_COUNT; ++i) {
				time.history[i] = deltaSeconds;
			}
			time.historySum = FRAME_TIME_HISTORY_COUNT * deltaSeconds;
		}
		else
		{
			time.historySum += deltaSeconds - time.history[time.historyNext]; // new - oldest
			time.history[time.historyNext] = deltaSeconds;
			time.historyNext = (time.historyNext + 1) % FRAME_TIME_HISTORY_COUNT;
		}

		deltaSeconds = time.historySum / FRAME_TIME_HISTORY_COUNT;
	}

	time.deltaSeconds = Min(deltaSeconds, MAX_FRAME_SECONDS);
	time.totalSeconds += time.deltaSeconds;
}

ENGINE_API void EngineFrame(Host &host)
{
	PROFILE_THREAD("UpdateAndRender");
	PROFILE_FRAME();

	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	// Put in graphics.cpp?
	gfx.guiVertexCount = 0;
	gfx.guiBatchCount = 0;

	{
		PROFILE_BLOCK(Update);

		GameBeginFrame(engine.game);
		GameApplyStop(engine);
		SceneApplyChanges(engine);
		GraphicsApplyChanges(engine, host);
		LocalizationApplyChanges(engine, host);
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
		CompactFonts(engine.gfx);

		PrepareScene(engine);
	}

	if ( gfx.deviceInitialized && IsValidSwapchain(gpu) && !host.window->hidden )
	{
		PROFILE_BLOCK(RenderGraphics);
		RenderGraphics(engine);
	}

	UpdateFrameTime(engine.time);
}

ENGINE_API void EnginePreRenderAudio(Host &host)
{
	PROFILE_THREAD("Audio");
	PROFILE_FLUSH();
	PROFILE_BLOCK(PreRenderAudio);
	Engine &engine = GetEngine();
	PreRenderAudio(engine.audio);
}

ENGINE_API void EngineRenderAudio(Host &host, AudioBuffer &audioBuffer)
{
	PROFILE_FLUSH();
	PROFILE_BLOCK(RenderAudio);
	Engine &engine = GetEngine();
	RenderAudio(engine, audioBuffer);
}

ENGINE_API void EngineWindowCleanup(Host &host)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	WaitIdleAndResetStaging(gfx);
	DestroyRenderTargets(gfx, gfx.renderTargets);
	DestroySwapchain(gpu);
	CleanupGraphicsSurface(gpu);
}

ENGINE_API void EngineCleanupSystems(Host &host)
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
#include "localization.cpp"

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
