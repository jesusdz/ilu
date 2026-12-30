#ifndef ENGINE_H
#define ENGINE_H

#ifndef ILU_H
#error "ilu.h must be included before this header"
#endif

////////////////////////////////////////////////////////////////////////////////////////////////////
// Strings
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "strings.generated.h"
#include "strgen/strgen.h"


////////////////////////////////////////////////////////////////////////////////////////////////////
// Reflection engine
////////////////////////////////////////////////////////////////////////////////////////////////////

// Reflex consumes what it produces, so it's included right before including reflex.h
#define REFLEX_GENERATED_DECLARATION
#include "reflex.generated.h"

// Every type used by a reflected member needs a PropertyOps_<Type>, see properties.cpp
#define REFLEX_OPS(Type) &PropertyOps_##Type

#include "reflex/reflex.h"


////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Reflected properties
////////////////////////////////////////////////////////////////////////////////////////////////////

struct WriteContext;
struct DParser;

struct ReflexOps
{
	bool (*edit)(const ReflexMember &member, void *field);
	void (*write)(WriteContext &ctx, const ReflexMember &member, const void *field); // The value only
	bool (*parse)(DParser &parser, const ReflexMember &member, void *field);
};

typedef ReflexID PropertyType;

inline bool IsIDProperty(PropertyType type)
{
	const bool res = type == ReflexID_ID;
	return res;
}

// Never used. Engine code names these flags, and reflex only generates the ones it finds in a tag
REFLEX()
struct EngineMetaTags
{
	REFLEX(Material, Sprite, Font, Layer, ParticleEffect, Sound, Music, Entity, Room, Prefab, Script)
	ID id;
};

inline ReflexID PropertyIDType(const ReflexMember &member)
{
	const ReflexMetaFlags flags = IsIDProperty(member.reflexId) ? member.meta.flags : 0;
	if ( flags & ReflexMetaFlag_Material )       return ReflexID_Material;
	if ( flags & ReflexMetaFlag_Sprite )         return ReflexID_Sprite;
	if ( flags & ReflexMetaFlag_Font )           return ReflexID_Font;
	if ( flags & ReflexMetaFlag_Layer )          return ReflexID_Layer;
	if ( flags & ReflexMetaFlag_ParticleEffect ) return ReflexID_ParticleEffect;
	if ( flags & ReflexMetaFlag_Sound )          return ReflexID_Sound;
	if ( flags & ReflexMetaFlag_Music )          return ReflexID_Music;
	if ( flags & ReflexMetaFlag_Entity )         return ReflexID_Entity;
	if ( flags & ReflexMetaFlag_Room )           return ReflexID_Room;
	if ( flags & ReflexMetaFlag_Prefab )         return ReflexID_Prefab;
	return ReflexID_Null;
}

inline const ReflexMember *FindProperty(const ReflexStruct &type, String name)
{
	for (u32 i = 0; i < type.memberCount; ++i) {
		if ( StrEq(name, type.members[i].name) ) {
			return &type.members[i];
		}
	}
	return nullptr;
}

inline const ReflexMember *FindProperty(const ReflexStruct &type, const char *name)
{
	return FindProperty(type, MakeString(name));
}

////////////////////////////////////////////////////////////////////////
// Property descriptors

// Room for the largest property type, float4 today
constexpr u32 MAX_PROPERTY_VALUE_SIZE = 16;

// The value is kept by name rather than as a copy of the whole script, so it still finds
// its member after a reload moves the members around
struct PropertyDesc
{
	const char *name;
	byte value[MAX_PROPERTY_VALUE_SIZE]; // The member's bytes
	PropertyType type;
};

////////////////////////////////////////////////////////////////////////
// Property pool

#define ARRAY_POOL_NAME PropertyDescPool
#define ARRAY_POOL_TYPE PropertyDesc
#define ARRAY_POOL_SIZE_CLASS_COUNT 64
#include "ilu_array_pool.h"

inline PropertyDescArray MakePropertyDescArray(const ReflexStruct &type, const void *base, PropertyDescPool &pool)
{
	const ReflexMember *members[128] = {};
	u32 memberCount = 0;
	ASSERT( type.memberCount <= ARRAY_COUNT(members) );

	for (u32 i = 0; i < type.memberCount; ++i)
	{
		const ReflexMember &member = type.members[i];
		const u32 size = ReflexGetTypeSize(member.reflexId);

		if ( size > MAX_PROPERTY_VALUE_SIZE ) {
			LOG(Warning, "<%s> property <%s> is too large to be stored, it is skipped.\n", type.name, member.name);
			continue;
		}

		members[memberCount++] = &member;
	}

	PropertyDescArray properties = AllocArray(pool, memberCount);
	for (u32 i = 0; i < memberCount; ++i)
	{
		const ReflexMember &member = *members[i];
		const u32 size = ReflexGetTypeSize(member.reflexId);
		PropertyDesc &property = properties[i];
		property = {
			.name = member.name,
			.type = member.reflexId,
		};
		MemCopy(property.value, (const byte*)base + member.offset, size);
	}

	return properties;
}

inline void ApplyPropertyDescArray(const ReflexStruct &type, void *base, const PropertyDescArray &properties)
{
	for (u32 i = 0; i < properties.count; ++i)
	{
		const PropertyDesc &property = properties[i];
		const ReflexMember *member = FindProperty(type, property.name);

		if ( !member ) {
			LOG(Warning, "<%s> has no property named <%s>, its saved value is dropped.\n", type.name, property.name);
		} else if ( member->reflexId != property.type ) {
			LOG(Warning, "<%s> property <%s> changed type, its saved value is dropped.\n", type.name, property.name);
		} else {
			MemCopy((byte*)base + member->offset, property.value, ReflexGetTypeSize(member->reflexId));
		}
	}
}

////////////////////////////////////////////////////////////////////////
// Asset flags

enum AssetFlags
{
	// Not saved and hidden from the editor's asset lists. Transient previews have it, and so do
	// the builtins, which the engine recreates on its own.
	AssetFlag_DontSave = 1 << 0,
	// Owned by the engine, not by the scene, so SceneClean must leave it alone. These assets hold the
	// shared images bound in the global bind group, which nothing recreates after initialization.
	AssetFlag_Builtin = 1 << 1,
	// Loaded from the .dat, so its REFLEX(Bin) fields are filled and its REFLEX(Dev) ones are not.
	// Never stored: OpenAssets sets it on what it reads.
	AssetFlag_Bin = 1 << 2,
};

// The desc fields below are typed AssetFlags, but combining two enumerators yields an int that C++
// will not convert back to the enum on its own, so give the type the operator it is used as if it had.
inline AssetFlags operator|(AssetFlags a, AssetFlags b) { return (AssetFlags)((u32)a | (u32)b); }

inline bool IsAssetFromPackage(AssetFlags flags)
{
	return ( flags & AssetFlag_Bin ) != 0;
}

inline bool IsAssetFromFile(AssetFlags flags)
{
	return !IsAssetFromPackage(flags);
}

////////////////////////////////////////////////////////////////////////
// Geometry and vertices

typedef u16 Index;

REFLEX(Count)
enum GeometryType
{
	GeometryTypeCube,
	GeometryTypePlane,
	GeometryTypeScreen,
	GeometryTypeQuad,
	GeometryTypeSprite,
	GeometryTypeCount,
};

enum ShaderType
{
	ShaderTypeVertex,
	ShaderTypeFragment,
	ShaderTypeCompute
};

struct Vertex
{
	float3 pos;
	float3 normal;
	float2 texCoord;
};

struct GuiVertex
{
	float3 pos;
	float2 texCoord;
	rgba color;
	f32 intensity;
};

struct ParticleVertex
{
	float3 pos;
	float2 texCoord;
	rgba color;
	f32 intensity;
};

struct DistortionVertex
{
	float3 pos;
	float2 texCoord;
	f32 strength;
};

enum DrawSpace : u8
{
	DrawSpace_World,
	DrawSpace_Screen,
};

struct DrawBatch
{
	Image image;
	u32 vertexIndex;
	u32 vertexCount;
	DrawSpace space;
};

REFLEX()
enum LightType
{
	LightType_Point,
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Builtin IDs
////////////////////////////////////////////////////////////////////////////////////////////////////

// Saved data refers to these by value, so never renumber one that already exists in a
// scene file: append instead.
enum BuiltinID
{
	BuiltinID_DefaultTexture = 1, // 0 is reserved for invalid ID
	BuiltinID_NoiseTexture,
	BuiltinID_DefaultMaterial,
	BuiltinID_FountainParticleEffect,
	BuiltinID_FireParticleEffect,
	BuiltinID_DefaultFont,
	BuiltinID_Count,
};
CT_ASSERT(BuiltinID_Count <= ILU_ID_FIRST_DYNAMIC_SLOT);


////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Scripts
////////////////////////////////////////////////////////////////////////////////////////////////////

constexpr u32 MAX_SCRIPTS = 64;
constexpr u16 NULL_SCRIPT = 0; // Registry slot of the script that does nothing
constexpr u32 MAX_SCRIPT_PROPERTIES = 16;

// Structs tagged REFLEX(Script) are the ones that can be registered as scripts
constexpr u32 SCRIPT_DATA_ALIGN = 16;

constexpr u32 SCRIPT_SIZE_CLASS_COUNT = 64;
constexpr u32 MAX_POOLED_SCRIPT_DATA_SIZE = SCRIPT_SIZE_CLASS_COUNT * SCRIPT_DATA_ALIGN;
constexpr u32 SCRIPT_DATA_MEMORY = MB(1);
constexpr u32 PROPERTY_POOL_MEMORY = MB(1);
constexpr u32 DESC_POOL_MEMORY = MB(1);

// Per frame: DrawGui, then per step: Start -> RoomEnter -> Commit -> Simulate -> Follow -> triggers.
enum ScriptHookType
{
	ScriptHook_Register,  // Before Start, and again after each engine load: binds the game's static pointers
	ScriptHook_Start,
	ScriptHook_Commit,    // Applies global changes requested last step. GameController only
	ScriptHook_RoomEnter,
	ScriptHook_Simulate,  // Updates the script's own entity, may request global changes
	ScriptHook_Follow,    // Like Simulate, but sees where every entity ended up this step
	ScriptHook_DrawGui,   // Per frame, before the steps: may make requests, never changes gameplay state directly
	ScriptHook_Stop,
	ScriptHook_TriggerEnter,
	ScriptHook_TriggerExit,
	ScriptHook_TriggerStay,
	ScriptHook_Count,
};

typedef ReflexFunctor ScriptHook;

struct Script
{
	const ReflexStruct *reflexStruct; // Layout and properties, generated by reflex
	ScriptHook hooks[ScriptHook_Count];
};

inline const char *ScriptName(const Script &script)
{
	return script.reflexStruct->name;
}

struct ScriptDataBlock
{
	ScriptDataBlock *next;
};

// a block is never smaller than the link it has to store while it waits in a bucket.
CT_ASSERT(SCRIPT_DATA_ALIGN >= sizeof(void*));

struct ScriptDataPool
{
	Arena arena;
	ScriptDataBlock *freeLists[SCRIPT_SIZE_CLASS_COUNT];
};

////////////////////////////////////////////////////////////////////////
// Binary data

#pragma pack(push, 1)

struct BinLocation
{
	u32 offset;
	u32 size;
};

struct BinScriptPropertyDesc
{
	const char *name;
	ReflexID type;
	byte value[MAX_PROPERTY_VALUE_SIZE];
};

struct BinScriptDesc
{
	const char *name;
	u32 propertyCount;
	BinScriptPropertyDesc properties[MAX_SCRIPT_PROPERTIES];
};

#pragma pack(pop)

////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Audio
////////////////////////////////////////////////////////////////////////////////////////////////////

#define MAX_SOUNDS 16
#define MAX_VOICES 16
#define INVALID_VOICE_HANDLE 0u
#define AUDIO_FRAMES_PER_SECOND 48000u
#define AUDIO_CHANNEL_COUNT 2u
#define AUDIO_CHUNK_SAMPLE_COUNT (AUDIO_FRAMES_PER_SECOND * AUDIO_CHANNEL_COUNT / 8u)

#define MAX_MUSICS 16

REFLEX()
struct Sound
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX(Dev)
	const char *filename;
	REFLEX(Bin)
	u32 sampleCount;
	REFLEX(Bin)
	u32 samplingRate;
	REFLEX(Bin)
	u16 sampleSize;
	REFLEX(Bin)
	u16 channelCount;
	REFLEX(Bin)
	BinLocation location;
	AssetFlags flags;
};

enum AudioState
{
	AUDIO_STATE_IDLE,
	AUDIO_STATE_PLAYING,
	AUDIO_STATE_PAUSED,
};

// What the mixer needs from a sound, copied when the sound starts: the mixer never resolves
// the sound's ID, and the filename is copied because the sound's string can be freed with
//:q the scene's data arena while the mixer is still streaming from that file.
struct SoundSource
{
	u32 soundKey;
	u32 sampleCount;
	u32 packageOffset;
	bool fromPackage;
	FilePath filename;
};

struct Voice
{
	u32 handle;
	SoundSource sound;
	u32 playSampleIndex = 0;
	AudioState state;
};

struct AudioChunk
{
	u32 soundKey;
	u32 index;
	i16 samples[AUDIO_CHUNK_SAMPLE_COUNT];
	AudioChunk *prev;
	AudioChunk *next;
};

struct MusicSource
{
	bool fromPackage;
	u32 packageOffset;
	u32 packageSize;
	FilePath filepath;
	bool valid;
	bool reload;
};

#define AUDIO_CMD_QUEUE_CAPACITY 64

enum AudioCmdType : u32
{
	AudioCmd_PackageOpen,
	AudioCmd_PackageClose,
	AudioCmd_SetMasterVolume,
	AudioCmd_SetMusicVolume,
	AudioCmd_SetSoundVolume,
	AudioCmd_StopAll,
	AudioCmd_SoundPlay,
	AudioCmd_SoundPause,
	AudioCmd_SoundResume,
	AudioCmd_SoundStop,
	AudioCmd_SoundStopVoices,
	AudioCmd_MusicPlay,
	AudioCmd_MusicPause,
	AudioCmd_MusicStop,
	AudioCmd_MusicFade,
};

struct AudioCmd
{
	AudioCmdType type;
	u32 voiceHandle;
	f32 fadeSeconds;
	union {
		FilePath packagePath;    // AudioCmd_PackageOpen
		SoundSource sound;       // AudioCmd_SoundPlay
		u32 soundKey;            // AudioCmd_SoundStopVoices
		MusicSource music;       // AudioCmd_MusicPlay
		f32 volume;
	};
};

struct AudioCmdQueue
{
	AudioCmd slots[AUDIO_CMD_QUEUE_CAPACITY];
	volatile_u32 writePos;
	volatile_u32 readPos;
};

REFLEX()
struct Music
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX(Dev)
	const char *filename;
	REFLEX(Bin)
	BinLocation location;
	AssetFlags flags;
};

struct Audio
{
	u32 soundCount;
	Sound sounds[MAX_SOUNDS] = {};

	// voices[] is written only by the mixer, which picks the voice for each play.
	// The game names a play by its handle, never by a voice index.
	Voice voices[MAX_VOICES] = {};
	u32 nextVoiceHandle; // Game thread only

	AudioCmdQueue cmdQueue;

	// Circular list of audio chunks
	AudioChunk audioChunkSentinel;

	u32 musicCount;
	Music musics[MAX_MUSICS] = {};

	ID requestedMusic; // Music last delivered to the mixer by MusicPlay, game thread only

	// MOD tracks
	AudioState musicState;
	Arena musicArena;
	struct replay *musicReplay; // ibxm.h type
	u32 musicTickSampleCount;
	u32 musicTickReadIndex;
	i32 *musicTickSamples;

	// The mixer's own handle to the open package: a File carries a seek position, so the
	// game thread's engine.package.file must never be used from the mixing thread. Only the
	// mixer opens and closes it, through AudioOpenPackage and AudioClosePackage, so the queue
	// orders it after the StopAll that silences every voice reading from it.
	File packageFile;

	f32 masterVolume;
	f32 musicVolume;
	f32 soundVolume;
	f32 musicFade;
	f32 musicFadeTarget;
	f32 musicFadeStep;

	bool initialized;
};


////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Graphics
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Textures

REFLEX()
struct Texture
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX(Dev)
	const char *filename;
	REFLEX()
	u8 mipmap;
	REFLEX(Bin)
	u16 width;
	REFLEX(Bin)
	u16 height;
	REFLEX(Bin)
	u8 channels;
	REFLEX(Bin)
	BinLocation location;
	AssetFlags flags;

	Image image;
	bool ownsImage;
	uint2 size;
	u64 ts;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// Fonts

constexpr u8 MAX_FONTS = 8;
constexpr uint2 FONT_ATLAS_SIZE = { 256, 256 };
constexpr const char * DEFAULT_FONT_FILENAME = "editor/fonts/m5x7/m5x7.ttf";

enum FontCharset : u8
{
	FontCharset_Ascii,
	FontCharset_Latin1,
};

REFLEX()
struct Font
{
	REFLEX()
	ID id;

	REFLEX()
	const char *name;

	REFLEX(Dev)
	const char *filename;

	REFLEX()
	f32 emSize;

	REFLEX()
	u8 crisp;

	REFLEX()
	u8 charset;

	REFLEX(Bin)
	BinLocation location;

	AssetFlags flags;
	FontFace face;
};

////////////////////////////////////////////////////////////////////////
// Materials

REFLEX()
struct Material
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX()
	ID textureId;
	REFLEX()
	const char *pipelineName;
	REFLEX()
	f32 uvScale;
	AssetFlags flags;

	u16 pipelineIndex;   // Resolved from pipelineName
	u32 bufferOffset;    // Derived from the element index, so it moves with compaction
};

////////////////////////////////////////////////////////////////////////
// Render targets

constexpr u32 BLOOM_LEVEL_COUNT = 5;

struct RenderTargets
{
	uint2 sceneSize;
	f32 scenePixelsPerMeter;
	bool scaleSceneToDisplay;
	Image depthImage;
	Image sceneImage;
	Framebuffer sceneFramebuffer;
	Image distortionImage;
	Framebuffer distortionFramebuffer;
	Image effectsImage;
	Framebuffer effectsFramebuffer;

	bool hasBloom;
	Image bloomImages[BLOOM_LEVEL_COUNT];
	Framebuffer bloomDownsampleFramebuffers[BLOOM_LEVEL_COUNT];
	Framebuffer bloomUpsampleFramebuffers[BLOOM_LEVEL_COUNT - 1];
	Framebuffer bloomCompositeFramebuffer;

	Framebuffer displayFramebuffers[MAX_SWAPCHAIN_IMAGE_COUNT];

	Image shadowmapImage;
	Framebuffer shadowmapFramebuffer;

	Image idImage;
	Framebuffer idFramebuffer;

	bool initialized;
};

////////////////////////////////////////////////////////////////////////
// Camera

REFLEX(Count)
enum ProjectionType
{
	ProjectionPerspective,
	ProjectionOrthographic,
	ProjectionTypeCount,
};

// The light culling shader branches on globals.projectionType
CT_ASSERT(ProjectionPerspective == PROJECTION_PERSPECTIVE);
CT_ASSERT(ProjectionOrthographic == PROJECTION_ORTHOGRAPHIC);

struct Camera
{
	ProjectionType projectionType;
	float3 position;
	float2 orientation; // yaw and pitch
	f32 znear;
	f32 zfar;
	f32 height; // orthographic only: half the vertical size of the view volume
	f32 fovy;   // perspective only: vertical field of view, in degrees
};

////////////////////////////////////////////////////////////////////////
// Pipelines and shaders

// Code-only: never written to a file, so entries can be reordered or inserted freely.
// Asset files name a pipeline instead. Declared unconditionally, editor-only ones
// included, so the array shape does not depend on USE_EDITOR.
enum PipelineIndex
{
	Pipeline_Shading,
	Pipeline_Shading2D,
	Pipeline_Shading2DTile,
	Pipeline_Shading2DQuad,
	Pipeline_Shadowmap,
	Pipeline_Sky,
	Pipeline_Grid2D,
	Pipeline_Grid3D,
	Pipeline_Blit,
	Pipeline_Distortion,
	Pipeline_UI,
	Pipeline_ModelId,
	Pipeline_SpriteId,
	Pipeline_GuiWorld,
	Pipeline_GuiScreen,
	Pipeline_Particles,
	Pipeline_DistortionMap,
	Pipeline_Fog,
	Pipeline_BloomPrefilter,
	Pipeline_BloomDownsample,
	Pipeline_BloomUpsample,
	Pipeline_BloomComposite,
	Pipeline_ComputeSelect,
	Pipeline_LightBinning,
	Pipeline_Count,
};

struct ShaderAndPipelineDesc
{
	const char *vsName;
	const char *fsName;
	const char *renderPass;
	PipelineIndex index;
	PipelineDesc desc;
};

struct ShaderAndComputeDesc
{
	const char *csName;
	PipelineIndex index;
	ComputeDesc desc;
};

struct ShaderSourceDesc
{
	ShaderType type;
	const char *filename;
	const char *entryPoint;
	const char *name;
	const char *defines;
};

////////////////////////////////////////////////////////////////////////
// Graphics state

#define MAX_TEXTURES 4096
#define MAX_MATERIALS 4096
#define MAX_DYNAMIC_BIND_GROUPS 4096
#define MAX_GUI_BATCHES 512
#define MAX_PARTICLE_BATCHES 64
#define MAX_TEX_QUADS 4096

struct Graphics
{

	RenderTargets renderTargets;

	Buffer stagingBuffer;
	u32 stagingBufferOffset;
	bool inUploadContext;

	BufferArena globalVertexArena;
	BufferArena globalIndexArena;

	BufferChunk cubeVertices;
	BufferChunk cubeIndices;
	BufferChunk planeVertices;
	BufferChunk planeIndices;
	BufferChunk quadVertices;
	BufferChunk quadIndices;
	BufferChunk spriteVertices;
	BufferChunk spriteIndices;
	BufferChunk screenTriangleVertices;
	BufferChunk screenTriangleVertices90;
	BufferChunk screenTriangleVertices180;
	BufferChunk screenTriangleVertices270;
	BufferChunk screenTriangleIndices;

	Buffer globalsBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer entityBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer materialBuffer;
	Buffer computeBuffer;
	BufferView computeBufferView;
#if USE_EDITOR
	Buffer selectionBuffer;
	BufferView selectionBufferView;
#endif

	Buffer guiVertexBuffer[MAX_FRAMES_IN_FLIGHT];
	GuiVertex *guiVertices[MAX_FRAMES_IN_FLIGHT];
	GuiVertex *guiVerticesCPU;
	u32 guiVertexCount;
	DrawBatch guiBatches[MAX_GUI_BATCHES];
	u32 guiBatchCount;

	Buffer particleVertexBuffer[MAX_FRAMES_IN_FLIGHT];
	u32 particleVertexCount;
	DrawBatch particleBatches[MAX_PARTICLE_BATCHES];
	u32 particleBatchCount;

	Buffer distortionVertexBuffer[MAX_FRAMES_IN_FLIGHT];
	u32 distortionVertexCount;

	Buffer spriteDataBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer tileDataBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer layerDataBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer texQuadBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer lightBuffer[MAX_FRAMES_IN_FLIGHT];
	Buffer lightGridBuffer[MAX_FRAMES_IN_FLIGHT];

	Sampler pointSampler;
	Sampler linearSampler;
	Sampler shadowmapSampler;
	Sampler skySampler;
	Sampler screenSampler;
	Sampler bloomSampler;

	RenderPass litRenderPass;
	RenderPass distortionRenderPass;
	RenderPass effectsRenderPass;
	RenderPass bloomDownsampleRenderPass;
	RenderPass bloomUpsampleRenderPass;
	RenderPass shadowmapRenderPass;
	RenderPass idRenderPass;
	RenderPass displayRenderPass;

	u32 fontCount;
	Font fonts[MAX_FONTS];
	FontAtlas fontAtlas; // Shared by every font, baked again whenever one is created or removed
	Arena fontArena;     // Glyphs of every font, reset on each bake
	bool shouldBakeFontAtlas;

	u32 textureCount;
	Texture textures[MAX_TEXTURES];
	File packageFile; // The open .dat, where textures flagged AssetFlag_Bin read their pixels from

	u32 materialCount;
	Material materials[MAX_MATERIALS];
	bool shouldUpdateMaterials;

	BindGroupAllocator globalBindGroupAllocator;
	BindGroupAllocator materialBindGroupAllocator;
	BindGroupAllocator dynamicBindGroupAllocator[MAX_FRAMES_IN_FLIGHT];

	BindGroupLayout globalBindGroupLayout;

	// Updated each frame so we need MAX_FRAMES_IN_FLIGHT elements
	BindGroup globalBindGroups[MAX_FRAMES_IN_FLIGHT];
	u32 globalBindGroupUpdateMask;

	BindGroup materialBindGroups[MAX_MATERIALS]; // Parallel to materials
	bool shouldUpdateMaterialBindGroups;

	BindGroupDesc dynamicBindGroupDescs[MAX_DYNAMIC_BIND_GROUPS];
	BindGroup dynamicBindGroups[MAX_DYNAMIC_BIND_GROUPS];
	u32 dynamicBindGroupCount;

	Image whiteImage;
	Image pinkImage;
	Image grayImage;
	Image blackImage;
	Image noiseImage;

	ID skyTexture;
	ID defaultTexture;
	ID noiseTexture;
	ID defaultFont;
	ID defaultMaterial;

	Pipeline pipelines[Pipeline_Count];

	bool deviceInitialized;

	Camera camera;

	Camera viewCamera;
	bool viewInterpolate;
	f32 viewInterpolationAlpha;
	f32 viewFadeAmount;
};

////////////////////////////////////////////////////////////////////////
// Binary data

#pragma pack(push, 1)

struct BinShaderDesc
{
	const char *name;
	const char *entryPoint;
	ShaderType type;
	BinLocation location;
};

struct BinShader
{
	BinShaderDesc *desc;
	byte *spirv;
};


#pragma pack(pop)

////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Scene
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Scene descriptor

REFLEX()
struct SceneDesc
{
	REFLEX()
	ProjectionType projectionType;
	REFLEX(Color)
	float3 ambientLight;
	REFLEX(Room)
	ID defaultRoomId;
};

////////////////////////////////////////////////////////////////////////
// Components

enum ComponentType
{
	ComponentType_CameraRegion,
	ComponentType_Collider,
	ComponentType_Light,
	ComponentType_Model,
	ComponentType_Particles,
	ComponentType_Rope,
	ComponentType_Script,
	ComponentType_Sprite,
	ComponentType_Trigger,
	ComponentType_Count
};

enum ComponentBits
{
	Component_CameraRegion = (1<<ComponentType_CameraRegion),
	Component_Collider = (1<<ComponentType_Collider),
	Component_Light = (1<<ComponentType_Light),
	Component_Model = (1<<ComponentType_Model),
	Component_Particles = (1<<ComponentType_Particles),
	Component_Rope = (1<<ComponentType_Rope),
	Component_Script = (1<<ComponentType_Script),
	Component_Sprite = (1<<ComponentType_Sprite),
	Component_Trigger = (1<<ComponentType_Trigger),
};

typedef u32 ComponentFlags;

const char *ComponentNames[] =
{
	"CameraRegion",
	"Collider",
	"Light",
	"Model",
	"Particles",
	"Rope",
	"Script",
	"Sprite",
	"Trigger",
};

const char *ComponentFieldNames[] =
{
	"cameraRegion",
	"collider",
	"light",
	"model",
	"particles",
	"rope",
	"script",
	"sprite",
	"trigger",
};

CT_ASSERT(ComponentType_Count == ARRAY_COUNT(ComponentNames));
CT_ASSERT(ComponentType_Count < sizeof(ComponentFlags) * 8);

inline const ReflexStruct *ComponentReflexStruct(ComponentType type)
{
	char name[64];
	SPrintf(name, "%sComponent", ComponentNames[type]);
	return ReflexGetStructFromName(name);
}

////////////////////////////////////////////////////////////////////////
// Model component

REFLEX(Component)
struct ModelComponent
{
	ID entityId;

	// Descriptor
	REFLEX(Material)
	ID materialId;
	REFLEX()
	GeometryType geometryType;

	// Runtime
	BufferChunk vertices;
	BufferChunk indices;
};

////////////////////////////////////////////////////////////////////////
// Sprite component

REFLEX(Component)
struct SpriteComponent
{
	ID entityId;

	// Descriptor
	REFLEX(Sprite)
	ID spriteId;

	// Runtime
	bool flipX;
	bool animPaused;
	ID animSpriteId; // The sprite animSeconds was started for: changing spriteId restarts it
	f32 animSeconds;
	u32 animFrame;
};

////////////////////////////////////////////////////////////////////////
// Light component

REFLEX(Component)
struct LightComponent
{
	ID entityId;

	// Descriptor
	REFLEX()
	LightType type;
	REFLEX(Color)
	float3 color;
	REFLEX()
	f32 intensity;
	REFLEX()
	f32 radius;
	REFLEX()
	f32 zOffset;
};

////////////////////////////////////////////////////////////////////////
// Collider component

REFLEX(Component)
struct ColliderComponent
{
	ID entityId;

	// Descriptor
	REFLEX()
	float2 size;
	REFLEX()
	float2 offset;
	REFLEX(Bool)
	u8 solid;
};

////////////////////////////////////////////////////////////////////////
// Camera region component

REFLEX(Component)
struct CameraRegionComponent
{
	ID entityId;

	// Descriptor
	REFLEX()
	float2 size;
	REFLEX()
	float2 offset;

	// Runtime
	bool revealed;
};

////////////////////////////////////////////////////////////////////////
// Particles component

REFLEX(Component)
struct ParticlesComponent
{
	ID entityId;

	// Descriptor
	REFLEX(ParticleEffect)
	ID effectId;
	REFLEX(Bool)
	u8 playOnStart;
	REFLEX(Bool)
	u8 prewarm;

	// Runtime
	u8 playing;
	f32 emitAccum; // ???
	f32 elapsedTime; // from 0 to duration
	f32 culledSeconds; // Emission skipped since going out of view, prewarmed back on return
};

////////////////////////////////////////////////////////////////////////
// Rope component

constexpr u32 MAX_ROPE_SEGMENTS = 32;
constexpr u32 MAX_ROPE_NODES = MAX_ROPE_SEGMENTS + 1;

REFLEX(Component)
struct RopeComponent
{
	ID entityId;

	// Descriptor
	REFLEX()
	u32 segmentCount;
	REFLEX()
	f32 segmentLength;
	REFLEX(Sprite)
	ID spriteId;
	REFLEX(Bool)
	u8 spritePerSegment;

	// Runtime
	u32 nodeCount;
	float2 nodes[MAX_ROPE_NODES];
	float2 prevNodes[MAX_ROPE_NODES]; // Verlet velocity, and the render interpolation start
	f32 invMasses[MAX_ROPE_NODES];

	bool gripped; // Set by HoldRope for every step the rope is held, used and cleared by the next SimulateRopes
	f32 gripDistance;
	f32 gripInvMass;
	float2 gripAcceleration;
};

////////////////////////////////////////////////////////////////////////
// Script component

REFLEX(Component)
struct ScriptComponent
{
	ID entityId;
	const char *name; // Interned, and what a reload re-resolves structIndex from
	u16 structIndex;  // NULL_SCRIPT until a script is assigned, and again if a reload drops it
	bool started;
	bool registered;  // Cleared by every engine load, so Register binds the new DLL's statics again
	u32 dataSize;   // Which bucket data returns to, still known once the script is gone
	byte *data;
};

////////////////////////////////////////////////////////////////////////
// Trigger component

constexpr u32 MAX_TRIGGER_OVERLAPS = 4;

REFLEX(Component)
struct TriggerComponent
{
	ID entityId;

	REFLEX()
	float2 size;

	// Runtime
	u32 overlapCount;
	ID overlapIds[MAX_TRIGGER_OVERLAPS]; // Colliders inside the region as of the last step
};

////////////////////////////////////////////////////////////////////////
// Component descriptors

struct ComponentDesc
{
	ComponentType type;
	const char *scriptName; // Only for ScriptComponents
	PropertyDescArray properties;
};

#define ARRAY_POOL_NAME ComponentDescPool
#define ARRAY_POOL_TYPE ComponentDesc
#define ARRAY_POOL_SIZE_CLASS_COUNT ComponentType_Count
#include "ilu_array_pool.h"

////////////////////////////////////////////////////////////////////////
// Entities

REFLEX()
struct EntityDesc
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX(Room)
	ID roomId;
	REFLEX(Layer)
	ID layerId;
	// Transform
	REFLEX()
	float3 pos;
	REFLEX()
	f32 scale;

	ComponentDescArray components;
};

#define MAX_PREFAB_ENTITIES 16

#define ARRAY_POOL_NAME EntityDescPool
#define ARRAY_POOL_TYPE EntityDesc
#define ARRAY_POOL_SIZE_CLASS_COUNT MAX_PREFAB_ENTITIES
#include "ilu_array_pool.h"

enum Activity : u8
{
	Activity_Dormant,
	Activity_Sleepy,
	Activity_Active,
	Activity_Suspended,
};

REFLEX()
struct Entity
{
	ID id;
	const char *name;
	REFLEX(Room)
	ID roomId; // Can be none
	REFLEX(Layer)
	ID layerId; // Can be none, and a global entity can have one
	// Transform
	float3 position;
	float3 prevPosition;
	f32 scale;

	bool visible;
	bool culled;
	Activity activity;
};

////////////////////////////////////////////////////////////////////////
// Effects

REFLEX()
struct ParticleEffect
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;

	// Look
	REFLEX(Sprite)
	ID spriteID;
	// color, intensity, size and distortion read begin -> end over the particle's life
	REFLEX(Color)
	float4_range color;
	// Multiplies the color, not its alpha. Above 1 the particle reaches the bloom threshold
	REFLEX()
	f32_range intensity;
	REFLEX()
	f32_range size;
	// Positive bulges, negative pinches; 1 moves the scene up to the particle radius
	REFLEX()
	f32_range distortion;

	// Emission
	REFLEX()
	f32 rate;
	REFLEX()
	u32 burstCount;
	REFLEX()
	f32 duration;
	REFLEX(Bool)
	u8 loop;

	// Per-particle spawn ranges
	REFLEX()
	f32_range lifetime;
	REFLEX()
	f32_range speed;
	REFLEX()
	f32_range angle;

	// Shape
	REFLEX()
	float3 spawnOffset;
	REFLEX()
	float3 spawnExtent;

	// Simulation
	REFLEX()
	float3 gravity;
	REFLEX()
	f32 drag;
	REFLEX(Bool)
	u8 worldSpace;

	// Runtime fields ///////////
	f32 dragFactor;
	f32 reach; // Furthest a particle can show from its emitter, ignoring drag
};

struct Particle
{
	float3 pos;
	float3 vel;
	f32 age;
	f32 lifetime;
	ID effectId;
	ID entityId;
};

////////////////////////////////////////////////////////////////////////
// Sprites

// Resolved form of the descriptor: size filled in from the texture when the desc left
// it at zero, frameCount forced to at least one, textureId guaranteed to resolve.
REFLEX()
struct Sprite
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX()
	ID textureId;
	REFLEX()
	uint2 pos;
	REFLEX()
	uint2 size;
	REFLEX()
	u32 frameCount;
	REFLEX()
	u32 fps;
	REFLEX()
	u8 loop;
	// Pixel of the frame drawn at the entity's position; tiles ignore it. flipX mirrors the
	// frame in place, so turning around keeps it still only if this centers it on the collider.
	REFLEX()
	int2 origin;
};

struct SpriteAnimState
{
	f32 elapsedTime;
	u32 currentFrame;
};

////////////////////////////////////////////////////////////////////////
// Tile grid, rooms and layers

#define ART_PIXELS_PER_METER 16
#define GAME_CAMERA_FOVY 60.0f
#define TILE_SIZE_PIXELS 16.0f // size of each grid cell, in pixels (at ART_PIXELS_PER_METER scale)
#define MAX_LAYERS 4
#define LAYER_DEPTH_NEAR 8.0f // Closer than this, the game camera's near plane clips it
#define LAYER_DEPTH_FAR -100.0f
#define LAYER_DEPTH_BACKGROUND (LAYER_DEPTH_FAR - 2.0f) // Within the range of the editor's 2D camera (EditorInitialize)

constexpr u32 COLLIDER_SOLID = 1;
constexpr u32 COLLIDER_PLATFORM = 2;
constexpr u32 COLLIDER_LADDER = 3;

struct TileDesc
{
	i16 x;
	i16 y;
	// Which member applies is decided by the owning LayerDesc::isCollider. Both are
	// four bytes wide, so the raw u32 doubles as the serialized view of either.
	union
	{
		ID spriteId;
		u32 collider;
	};
};

REFLEX()
struct LayerDesc
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	REFLEX()
	bool isBase;
	REFLEX()
	bool visible;
	REFLEX()
	bool isCollider;
	REFLEX()
	bool isBackground;
	REFLEX()
	f32 depth;
	TileDesc *tiles; // non-empty grid cells only
	u32 tileCount;
};

REFLEX()
struct RoomDesc
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	LayerDesc layers[MAX_LAYERS];
	u32 layerCount;
};

union Cell
{
	ID spriteId;
	u32 collider;
};

#define CELL_CHUNK_SIZE 8 // cells per side, a power of two
constexpr u32 CELL_CHUNK_MEMORY = MB(4);

struct CellChunk
{
	CellChunk *next;
	i32 x, y; // cell offset
	Cell cells[CELL_CHUNK_SIZE][CELL_CHUNK_SIZE];
};

struct CellGrid
{
	// Hash table of linked list of cell chunks
	CellChunk* chunks[1024];
};

// Chunks of every layer come from here. A chunk left with no cells goes back to the
// free list, which links through the same next pointer the hash buckets use.
struct CellChunkPool
{
	Arena arena;
	CellChunk *firstFree;
};

REFLEX()
struct Layer
{
	bool initialized;
	ID id;
	const char *name;
	bool isBase; // Room's reference layer
	bool visible;
	bool isCollider;
	bool isBackground;
	int2 pos;   // Bounds of the filled cells in world cells, see UpdateLayerBounds
	uint2 size; // (size zero while the layer is empty)
	// Keyed by room-local cell coordinates, see Room::origin
	CellGrid cells;
	f32 depth; // depth in world units
	float2 depthOffset; // Set when the room changes (UpdateLayerTransforms): keeps sprite pixels the
	f32 depthScale;     // same size on screen at any depth under the game's perspective camera
	float2 renderOffset; // rendered xy = renderScale * xy + renderOffset
	f32 renderScale;     // Picked each frame in RenderGraphics: depth pair, identity in 2D, or a Background fit
};

REFLEX()
struct Room
{
	ID id;
	const char *name;
	int2 origin; // World cell of local (0,0): cells are stored relative to it, so a move only changes this
	int2 pos;    // Bounds of the base and collider layers together in world cells, see UpdateRoomBounds
	uint2 size;
	Layer layers[MAX_LAYERS];
	u32 layerCount;
};

////////////////////////////////////////////////////////////////////////
// Prefabs

REFLEX()
struct Prefab
{
	REFLEX()
	ID id;
	REFLEX()
	const char *name;
	EntityDescArray entities;
};

// Prefab themselves are descriptors
typedef Prefab PrefabDesc;

////////////////////////////////////////////////////////////////////////
// Scene state

#define MAX_ENTITIES 4096
#define MAX_SPRITES 4096
#define MAX_ROOMS 256
#define MAX_PREFABS 256
#define MAX_TILES (16 * 16 * 8 * MAX_ROOMS)
#define MAX_TILE_LAYERS 256

constexpr u32 MAX_PARTICLES = 2048;
constexpr u32 MAX_PARTICLE_EFFECTS = 64;

#define MAX_MODEL_COMPONENTS 1024
#define MAX_SPRITE_COMPONENTS 1024
#define MAX_LIGHT_COMPONENTS 1024
#define MAX_PARTICLES_COMPONENTS 1024
#define MAX_COLLIDER_COMPONENTS 1024
#define MAX_SCRIPT_COMPONENTS 1024
#define MAX_CAMERA_REGION_COMPONENTS 256
#define MAX_TRIGGER_COMPONENTS (MAX_ROOMS * 4)
#define MAX_ROPE_COMPONENTS 256

constexpr u16 NO_COMPONENT = U16_MAX;

struct ComponentPool
{
	byte *items;
	u32 stride;
	u32 count;
	u32 capacity;
};

struct Scene
{
	ProjectionType projectionType;
	float3 ambientLight;
	ID defaultRoomId;

	u32 roomCount;
	Room rooms[MAX_ROOMS];

	u32 entityCount;
	Entity entities[MAX_ENTITIES];
	// Doubles as the presence test: a type an entity does not have reads NO_COMPONENT
	// here, so there is no separate flag to keep in step with it.
	u16 entityComponentIndex[MAX_ENTITIES][ComponentType_Count];

	ComponentPool componentPools[ComponentType_Count];

	// Each pool is packed, so removing a component swaps the last one down into the
	// hole. The moved component names its own entity, which is what lets that swap
	// repoint the entity back at its new slot.
	// SceneInitialize binds one pool per array, and checks that none is left out.
	ModelComponent modelComponents[MAX_MODEL_COMPONENTS];
	SpriteComponent spriteComponents[MAX_SPRITE_COMPONENTS];
	LightComponent lightComponents[MAX_LIGHT_COMPONENTS];
	ParticlesComponent particlesComponents[MAX_PARTICLES_COMPONENTS];
	ColliderComponent colliderComponents[MAX_COLLIDER_COMPONENTS];
	ScriptComponent scriptComponents[MAX_SCRIPT_COMPONENTS];
	CameraRegionComponent cameraRegionComponents[MAX_CAMERA_REGION_COMPONENTS];
	TriggerComponent triggerComponents[MAX_TRIGGER_COMPONENTS];
	RopeComponent ropeComponents[MAX_ROPE_COMPONENTS];

	u32 particleEffectCount;
	ParticleEffect particleEffects[MAX_PARTICLE_EFFECTS];

	RandomSeries particleRandom;

	u32 particleCount;
	Particle particles[MAX_PARTICLES];

	u32 spriteCount;
	Sprite sprites[MAX_SPRITES];
	SpriteAnimState spriteAnimStates[MAX_SPRITES]; // Parallel to sprites

	u32 prefabCount;
	Prefab prefabs[MAX_PREFABS];
};

////////////////////////////////////////////////////////////////////////
// Binary data

#pragma pack(push, 1)

struct BinEntityDesc
{
	ID id;
	const char *name;
	ID roomId;
	ID materialId;
	ID spriteId;
	ID layerId;
	float3 pos;
	f32 scale;
	GeometryType geometryType;
	ComponentFlags components;
	LightType lightType;
	float3 lightColor;
	f32 lightIntensity;
	f32 lightRadius;
	f32 lightZOffset;
	ID particlesEffectId;
	u8 particlesPlayOnStart;
	u8 particlesPrewarm;
	float2 colliderSize;
	float2 colliderOffset;
	u8 colliderSolid;
	float2 cameraRegionSize;
	float2 cameraRegionOffset;
	float2 triggerSize;
	u32 ropeSegmentCount;
	f32 ropeSegmentLength;
	ID ropeSprite;
	u8 ropeSpritePerSegment;
	BinScriptDesc script;
};

struct BinLayerDesc
{
	ID id;
	const char *name;
	u8 isBase;
	u8 visible;
	u8 isCollider;
	u8 isBackground;
	f32 depth;
	BinLocation tiles; // payload of TileDesc entries; count == tiles.size / sizeof(TileDesc)
};

struct BinRoomDesc
{
	ID id;
	const char *name;
	u32 layerCount;
	BinLayerDesc layers[MAX_LAYERS];
};

struct BinPrefabDesc
{
	ID id;
	const char *name;
	u32 entityCount;
	BinEntityDesc entities[MAX_PREFAB_ENTITIES];
};

struct BinEntity
{
	BinEntityDesc *desc;
};

struct BinPrefab
{
	BinPrefabDesc *desc;
};

struct BinRoom
{
	BinRoomDesc *desc;
	TileDesc *tiles[MAX_LAYERS];
};

#pragma pack(pop)

////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Game
////////////////////////////////////////////////////////////////////////////////////////////////////

enum GameRunState
{
	GameStateStopped,
	GameStateStarting,
	GameStateRunning,
	GameStateStopping,
	GameStateCount,
};

struct InputButton
{
	u8 press : 1;
	u8 pressed : 1;
	u8 release : 1;
};

struct GameTouch
{
	float2 pos;      // In gui coordinates, the space Gui calls draw in
	float2 startPos;
	InputButton button;
};

struct GameInput
{
	float2 move;
	InputButton jump;
	InputButton action;
	InputButton menu;

	bool touchesEnabled; // Gui is driven by touches rather than by buttons and focus
	GameTouch touches[ARRAY_COUNT(Window::touches)];
};

// Input edge latching
//
// This is a method to accumulate and retain input state so that Simulate, which can
// be executed more or less often than the platform update, doesn't miss input events.

struct InputAccumulator
{
	Gamepad gamepad;
	Keyboard keyboard;

	Touch touches[ARRAY_COUNT(Window::touches)];

	bool keyPendingRelease[K_COUNT];
	bool buttonPendingRelease[ARRAY_COUNT(Gamepad::buttons)];
	bool touchPendingRelease[ARRAY_COUNT(Window::touches)];
};

constexpr f32 SIMULATE_SECONDS = (1.0f / 60.0f);
constexpr u32 SLEEPY_STEP_INTERVAL = 4;
constexpr f32 MAX_FRAME_SECONDS = 0.25f; // avoid catch-up bursts after stalls (hot-reload, shader compiles...)
constexpr u32 ROOM_STACK_SIZE = 8;
constexpr u32 GUI_FONT_STACK_SIZE = 8;
constexpr u32 GUI_BOX_STACK_SIZE = 8;

enum SceneRequestType
{
	SceneRequest_None,
	SceneRequest_New,
	SceneRequest_LoadTxt,
	SceneRequest_LoadPackage,
};

enum RoomRequestType
{
	RoomRequest_None,
	RoomRequest_Set,
	RoomRequest_Push,
	RoomRequest_Pop,
	RoomRequest_Reset,
};

enum TransitionType
{
	Transition_None,
	Transition_Fade,
};

enum TransitionPhase
{
	TransitionPhase_Idle,
	TransitionPhase_Out,
	TransitionPhase_Covered,
	TransitionPhase_In,
};

struct Transition
{
	TransitionType type;
	f32 outSeconds;
	f32 coveredSeconds;
	f32 inSeconds;
	float4 color;
	f32 coveredMusicVolume;
	f32 musicVolume;
};

struct GuiBox
{
	float2 pos;
	float2 size;
	float2 anchor;
};

struct Game
{
	GameRunState runState;
	bool paused;

	SceneRequestType sceneRequest;
	FilePath sceneRequestPath;
	bool restartAfterSceneRequest;
	FilePath sceneTxtPath;

	InputAccumulator accumulatedInput;
	GameInput input;

	f32 deltaSeconds;
	f32 accumulatedSeconds;
	u32 stepCount;
	float3 prevCameraPosition;
	bool cutInterpolation; // The next frame renders without interpolating, cleared by the renderer
	bool showFog;          // Set by game code through ShowFog, reset on every start

	ID currentEntity;
	ID otherEntity; // The entity entering or exiting, during a trigger hook

	ID roomStack[ROOM_STACK_SIZE]; // Only changed in GameLoop, before Commit
	u32 roomStackDepth;
	RoomRequestType roomRequestType;
	ID roomRequestId;

	Transition transition;
	TransitionPhase transitionPhase;
	f32 transitionAmount;
	f32 prevTransitionAmount;
	f32 transitionCoveredSecondsLeft;

	ID teleportedEntity; // Set by EntityTeleport, cleared by the next trigger pass

	ID guiFontStack[GUI_FONT_STACK_SIZE];
	u32 guiFontStackDepth;

	GuiBox guiBoxStack[GUI_BOX_STACK_SIZE];
	u32 guiBoxStackDepth;

	GameInput guiInput;
	const void *guiActiveId;
	u32 guiActiveTouch;
	bool guiTouchMode;
	bool guiConsumedInput;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Data
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Text data

struct AssetDescriptors
{
	SceneDesc sceneDesc;

	ShaderSourceDesc *shaderDescs;
	u32 shaderDescCount;

	Texture *textureDescs;
	u32 textureDescCount;

	Font *fontDescs;
	u32 fontDescCount;

	Sprite *spriteDescs;
	u32 spriteDescCount;

	Material *materialDescs;
	u32 materialDescCount;

	ParticleEffect *particleEffectDescs;
	u32 particleEffectDescCount;

	EntityDesc *entityDescs;
	u32 entityDescCount;

	PrefabDesc *prefabDescs;
	u32 prefabDescCount;

	RoomDesc *roomDescs;
	u32 roomDescCount;

	Sound *soundDescs;
	u32 soundDescCount;

	Music *musicDescs;
	u32 musicDescCount;

	const char **rawFileNames;
	u32 rawFileCount;

	bool valid;
};

////////////////////////////////////////////////////////////////////////
// Binary data

REFLEX()
struct RawFile
{
	REFLEX()
	const char *name;
	REFLEX(Bin)
	BinLocation location;
};

constexpr u32 PackageVersion = 45; // 45: depth in the layers

#pragma pack(push, 1)

struct PackageHeader
{
	u32 magicNumber;
	u32 version;
	u32 sceneOffset;
	u32 shadersOffset;
	u32 shaderCount;
	u32 imagesOffset;
	u32 imageCount;
	u32 fontsOffset;
	u32 fontCount;
	u32 soundsOffset;
	u32 soundCount;
	u32 musicsOffset;
	u32 musicCount;
	u32 rawFilesOffset;
	u32 rawFileCount;
	u32 materialsOffset;
	u32 materialCount;
	u32 spritesOffset;
	u32 spriteCount;
	u32 particleEffectsOffset;
	u32 particleEffectCount;
	u32 entitiesOffset;
	u32 entityCount;
	u32 prefabsOffset;
	u32 prefabCount;
	u32 roomsOffset;
	u32 roomCount;
	u32 stringPoolOffset;
	u32 stringPoolSize;
};

#pragma pack(pop)


struct Package
{
	File file;

	PackageHeader header;

	SceneDesc scene;
	BinShader *shaders;
	Texture *images;
	Font *fonts;
	Sound *sounds;
	Music *musics;
	RawFile *rawFiles;
	Material *materials;
	Sprite *sprites;
	ParticleEffect *particleEffects;
	BinEntity *entities;
	BinPrefab *prefabs;
	BinRoom *rooms;
};


////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Localization
////////////////////////////////////////////////////////////////////////////////////////////////////

enum Language
{
	LanguageEnglish,
	LanguageSpanish,
	LanguageCount,
};

constexpr const char *LanguageSuffix[] = {
	"en",
	"es",
};

#define STRINGS_FILENAME_FORMAT "strings_%s.txt"

CT_ASSERT(ARRAY_COUNT(LanguageSuffix) == LanguageCount);

struct Localization
{
	Language language;
	const char *strings[MAX_STRINGS];
	Arena arena;
	bool needsReload;
};

CT_ASSERT(Str_Count <= MAX_STRINGS);


////////////////////////////////////////////////////////////////////////////////////////////////////
// TYPES: Engine
////////////////////////////////////////////////////////////////////////////////////////////////////

constexpr u32 FRAME_TIME_HISTORY_COUNT = 32;
constexpr u32 FRAME_TIME_MAX_OUTLIERS = 8;
constexpr f32 DEFAULT_FRAME_SECONDS = 1.0f / 60.0f;

struct FrameTime
{
	Clock lastClock;

	f32 deltaSeconds;
	f32 totalSeconds;

	f32 history[FRAME_TIME_HISTORY_COUNT];
	f32 historySum;
	u32 historyNext;
	u32 outlierCount;
};

struct Settings
{
	bool hotReload;
	bool emulateTouches; // The left mouse button acts as touch 0, to try touch gui on desktop
};

struct Engine
{
	IDPool idPool;

	Graphics gfx;
	Audio audio;
	Scene scene;
	Game game;
	ScriptDataPool scriptData;
	CellChunkPool cellChunks;
	Arena propertyArena;
	PropertyDescPool propertyPool;
	Arena descArena;
	EntityDescPool entityDescPool;
	ComponentDescPool componentDescPool;
	Localization localization;
#if USE_UI
	UI ui;
#endif
	Settings settings;
	FrameTime time;

	Package package;

	Arena dataArenaStates[2];
	u32 dataArenaStateCount;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Scripts
////////////////////////////////////////////////////////////////////////////////////////////////////

// The registry is rebuilt by RegisterScripts on every reload, so an index is only
// valid until the next one. Never hold one across a reload, hold the name instead.
void RegisterScripts(Engine &engine);
u32 ScriptCount();
const Script &GetScriptAt(u32 index);

ScriptComponent *AddScript(Scene &scene, ID entityId);
void SetScript(Engine &engine, ScriptComponent &component, const char *scriptName);
void RemoveScript(Engine &engine, ID entityId);
void RunScriptHooks(Engine &engine, ScriptHookType hook);
void ResetTriggers(Scene &scene);
void RunTriggerHooks(Engine &engine);

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Audio
////////////////////////////////////////////////////////////////////////////////////////////////////

bool InitializeAudio(Audio &audio, Arena &globalArena);

void RenderAudio(Audio &audio, AudioBuffer &audioBuffer);

bool LoadSoundFromWAVFile(const char *filename, Arena &arena, Sound &sound, void **outSamples);

void AudioSetMasterVolume(f32 volume);
void AudioSetMusicVolume(f32 volume);
void AudioSetSoundVolume(f32 volume);

Sound &GetSound(ID soundId);
ID CreateSound(Audio &audio, const Sound &soundDesc);
ID GetOrCreateSound(Audio &audio, const Sound &soundDesc);
void RemoveSound(ID soundId); // Deferred, takes effect on the next CompactAudio
void CompactAudio(Audio &audio);
u32 PlaySound(Audio &audio, ID soundId); // Returns a handle, INVALID_VOICE_HANDLE if soundId is invalid
void PauseSound(u32 handle);
void ResumeSound(u32 handle);
void StopSound(u32 handle);
void StopSoundVoices(ID soundId); // Stops every voice playing soundId and drops its cached chunks

Music &GetMusic(ID musicId);
ID CreateMusic(Audio &audio, const Music &musicDesc);
ID GetOrCreateMusic(Audio &audio, const Music &musicDesc);
void DestroyMusic(ID musicId);
void MusicPlay(Audio &audio, ID musicId); // The mixer loads it; a null ID resumes the paused track
void MusicPause();
void MusicStop(Audio &audio);
bool MusicIsPlaying(const Audio &audio);

void AudioOpenPackage(const char *filepath); // The mixer opens its own handle, after every earlier command
void AudioClosePackage();
void AudioStopAll(Audio &audio);

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Graphics
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Image loading

bool ReadImagePixels(Arena &arena, const char *filepath, ImagePixels &image);
ImagePixels ResizeImagePixels(Arena &arena, ImagePixels inputImagePixels, i32 w, i32 h);


////////////////////////////////////////////////////////////////////////
// Shader source and pipeline descriptor tables

ShaderSourceDesc *GetShaderSourceDescs();
u32 GetShaderSourceDescCount();

RenderPass FindRenderPassHandle(const Graphics &gfx, const char *name);

// Pipelines are named in asset files, so that adding or reordering one never invalidates
// a file. Compute pipelines are deliberately not searched: only a graphics pipeline can
// back a material.
PipelineIndex FindPipelineIndex(const char *name);
const char *GetPipelineName(u16 index);


////////////////////////////////////////////////////////////////////////
// Buffers and data upload

Buffer CreateStagingBuffer(Graphics &gfx);
Buffer CreateVertexBuffer(Graphics &gfx, u32 size);
Buffer CreateIndexBuffer(Graphics &gfx, u32 size);
BufferArena MakeBufferArena(Graphics &gfx, Buffer bufferHandle);
void UploadData(Graphics &gfx, const CommandList &commandList, const void *data, u32 size, Buffer destBuffer, u32 destOffset, u32 alignment = 0);
BufferChunk PushData(Graphics &gfx, const CommandList &commandList, BufferArena &arena, const void *data, u32 size, u32 alignment = 0);


////////////////////////////////////////////////////////////////////////
// Image management

void GenerateMipmaps(const GraphicsDevice &device, const CommandList &commandList, Image image);
Image CreateImageFromPixels(Graphics &gfx, const char *name, int width, int height, int channels, bool mipmap, const byte *pixels);
Image CreateImageFromPixels(Graphics &gfx, const ImagePixels &img, const char *name, bool createMipmaps);
void UpdateImageFromPixels(Graphics &gfx, Image image, const ImagePixels &img);


////////////////////////////////////////////////////////////////////////
// Texture management

Texture &GetTexture(ID id);
ID CreateTexture(Graphics &gfx, const Texture &desc, Image image);
ID CreateTexture(Graphics &gfx, const Texture &desc);
ID GetOrCreateTexture(Graphics &gfx, const Texture &desc);
Image GetTextureImage(Graphics &gfx, ID textureId, Image image);
void RemoveTexture(Graphics &gfx, ID textureId);
void CompactTextures(Graphics &gfx);
void RecreateModifiedTextures(Engine &engine);


////////////////////////////////////////////////////////////////////////
// Font management

Font &GetFont(ID id);
Font DefaultFontDesc();
ID CreateFont(Graphics &gfx, const Font &desc);
void RemoveFont(Graphics &gfx, ID fontId);
void CompactFonts(Graphics &gfx);


////////////////////////////////////////////////////////////////////////
// Material management

Material &GetMaterial(ID id);
u16 GetMaterialIndex(const Graphics &gfx, ID materialId);
void ResolveMaterial(Graphics &gfx, Material &material);
ID CreateMaterial(Graphics &gfx, const Material &desc);
ID GetOrCreateMaterial(Graphics &gfx, const Material &desc);
void RemoveMaterial(Graphics &gfx, ID materialId);
void CompactMaterials(Graphics &gfx);


////////////////////////////////////////////////////////////////////////
// Builtin geometry

BufferChunk GetVerticesForGeometryType(Graphics &gfx, GeometryType geometryType);
BufferChunk GetIndicesForGeometryType(Graphics &gfx, GeometryType geometryType);


////////////////////////////////////////////////////////////////////////
// Pipeline compilation

void CompileGraphicsPipeline(Engine &engine, Arena scratch, const ShaderAndPipelineDesc &shaderPipeDesc);
void CompileComputePipeline(Engine &engine, Arena scratch, const ShaderAndComputeDesc &shaderComputeDesc);
void RecompilePipelines(Engine &engine, Arena scratch);
void GraphicsApplyChanges(Engine &engine, const Host &host);


////////////////////////////////////////////////////////////////////////
// Dynamic bind groups

void ResetDynamicBindGroups(Graphics &gfx);
BindGroup GetOrCreateDynamicBindGroup(Graphics &gfx, const BindGroupDesc &bindGroupDesc);


////////////////////////////////////////////////////////////////////////
// Render targets

void CreateRenderTargets(Graphics &gfx, u32 sceneWidth = 0, u32 sceneHeight = 0);
void DestroyRenderTargets(Graphics &gfx, RenderTargets &renderTargets);


////////////////////////////////////////////////////////////////////////
// Device lifetime and bind groups

bool InitializeGraphics(Engine &engine, Arena &globalArena);
BindGroupDesc GlobalBindGroupDesc(const Graphics &gfx, u32 frameSlot);
void UpdateGlobalBindGroup(Graphics &gfx, u32 frameSlot);
BindGroupDesc MaterialBindGroupDesc(Graphics &gfx, const Material &material);
void UpdateMaterialBindGroups(Graphics &gfx);
void UploadMaterialData(Graphics &gfx);
void CreateMaterialBindGroup(Graphics &gfx, ID materialId);
void CreateMaterialBindGroups(Graphics &gfx);
void WaitIdleAndResetStaging(Graphics &gfx);
void CleanupGraphics(Graphics &gfx);


////////////////////////////////////////////////////////////////////////
// Framebuffer and swapchain queries

const Image GetDisplayImage(const Graphics &gfx);
Framebuffer GetDisplayFramebuffer(const Graphics &gfx);
Framebuffer GetShadowmapFramebuffer(const Graphics &gfx);

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Scene
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Scene lifetime

void SceneInitialize(Engine &engine);
void SceneCreate(Engine &engine);
void SceneClean(Engine &engine);


////////////////////////////////////////////////////////////////////////
// Scene requests

void SceneRequestNew(Engine &engine);
void SceneRequestLoadPackage(Engine &engine, const char *filepath);
void SceneApplyChanges(Engine &engine);


////////////////////////////////////////////////////////////////////////
// Particle effect management

ParticleEffect &GetParticleEffect(ID particleEffectId);
void ResolveParticleEffect(ParticleEffect &effect);
ID CreateParticleEffect(Engine &engine, const ParticleEffect &desc);
void RemoveParticleEffect(Scene &scene, ID particleEffectId);
void CompactParticleEffects(Scene &scene);

void UpdateParticles(Scene &scene, f32 deltaSeconds);
void PlayParticles(Scene &scene, ID entityId);
void StopParticles(Scene &scene, ID entityId);
void StartParticles(Scene &scene);
void ClearParticles(Scene &scene);

void ResetRopes(Scene &scene);
void SimulateRopes(Scene &scene, f32 deltaSeconds);


////////////////////////////////////////////////////////////////////////
// Sprite management

Sprite &GetSprite(ID spriteId);
u16 GetSpriteIndex(const Scene &scene, ID spriteId);
void ResolveSprite(const Graphics &gfx, Sprite &sprite);
ID CreateSprite(Engine &engine, const Sprite &desc);
ID FindSprite(const Scene &scene, ID textureId, uint2 pos, uint2 size);
ID GetOrCreateSprite(Engine &engine, const Sprite &desc);
void RemoveSprite(Scene &scene, ID spriteId);
void CompactSprites(Scene &scene);
void AnimateSprites(Scene &scene, f32 deltaSeconds);


////////////////////////////////////////////////////////////////////////
// Entity management

Entity &GetEntity(ID entityId);
u16 GetEntityIndex(const Scene &scene, ID entityId);
void EntitySetPosition(Entity &entity, float3 position);
void EntityTeleport(Entity &entity, float3 position);
EntityDesc GetEntityDesc(Engine &engine, ID entityId);
ID CreateEntity(Engine &engine, const EntityDesc &desc);
void AddComponent(Engine &engine, ID entityId, ComponentType type);
void AddComponent(Engine &engine, ID entityId, const ComponentDesc &desc);
void RemoveComponent(Engine &engine, ID entityId, ComponentType type);
ComponentDescArray GatherEntityComponentDescs(Engine &engine, ID entityId, ComponentDescPool &componentPool, PropertyDescPool &propertyPool);
ComponentDesc *PushComponentDesc(ComponentDescArray &components, ComponentType type);
ID CreateEntity(Engine &engine, const BinEntityDesc &desc);
void RemoveEntity(Engine &engine, ID entityId);
ID DuplicateEntity(Engine &engine, ID entityId);
void CompactEntities(Scene &scene);

u32 EntityDrawId(const Scene &scene, ID entityId);
ID EntityFromDrawId(u32 drawId);


////////////////////////////////////////////////////////////////////////
// Entity components

bool HasComponents(const Scene &scene, ID entityId, ComponentFlags components);

void *AddComponentSlot(Scene &scene, ID entityId, ComponentType type);
void RemoveComponentSlot(Scene &scene, ID entityId, ComponentType type);
void *GetComponentSlot(const Scene &scene, ID entityId, ComponentType type);

ModelComponent &GetModel(Scene &scene, ID entityId);
const ModelComponent &GetModel(const Scene &scene, ID entityId);
ID EntityMaterialId(const Scene &scene, ID entityId);
void SetModelGeometryType(Engine &engine, ModelComponent &model, GeometryType geometryType);

SpriteComponent &GetSprite(Scene &scene, ID entityId);
const SpriteComponent &GetSprite(const Scene &scene, ID entityId);
ID EntitySpriteId(const Scene &scene, ID entityId);

LightComponent &GetLight(Scene &scene, ID entityId);
const LightComponent &GetLight(const Scene &scene, ID entityId);

ParticlesComponent &GetParticles(Scene &scene, ID entityId);
const ParticlesComponent &GetParticles(const Scene &scene, ID entityId);

ColliderComponent &GetCollider(Scene &scene, ID entityId);
const ColliderComponent &GetCollider(const Scene &scene, ID entityId);

ScriptComponent &GetScript(Scene &scene, ID entityId);
const ScriptComponent &GetScript(const Scene &scene, ID entityId);

TriggerComponent &GetTrigger(Engine &engine, ID entityId);
const TriggerComponent &GetTrigger(const Engine &engine, ID entityId);


////////////////////////////////////////////////////////////////////////
// Prefab management

Prefab &GetPrefab(ID prefabId);
u16 GetPrefabIndex(const Scene &scene, ID prefabId);
ID CreatePrefab(Engine &engine, const PrefabDesc &desc);
ID CreatePrefab(Engine &engine, const BinPrefabDesc &desc);
void RemovePrefab(Scene &scene, ID prefabId);
void CompactPrefabs(Scene &scene);
ID InstantiatePrefab(Engine &engine, ID prefabId, ID roomId, float3 atPosition);


////////////////////////////////////////////////////////////////////////
// Tile grid

float2 GetWorld2DCoord(const Engine &engine, const Camera &camera, int2 pixelCoord);
int2 GetGridTileCoord(const Engine &engine, const Camera &camera, int2 pixelCoord);
void SetGridTileAtCoord(Engine &engine, Layer &layer, u32 collider, int2 coord); // coord in world cells
void SetGridTileAtCoord(Engine &engine, Layer &layer, ID spriteId, int2 coord);
const CellChunk *FindCellChunk(const Layer &layer, int2 localCoord); // Room-local coord, null where the layer has no chunk
u32 GetColliderAtWorldPos(float2 worldPos);
float2 FindSpawnPosition(ID roomId);
bool IsColliderInBox(float2 pos, float2 size, u32 collider);
bool FindSolidEntityTop(float2 pos, float2 size, f32 &top);


////////////////////////////////////////////////////////////////////////
// Room and layer management

Room &GetRoom(ID roomId);
u16 GetRoomIndex(const Scene &scene, ID roomId);
void CompactRooms(Scene &scene);
Layer &GetLayer(ID layerId);
u32 CreateLayer(Room &room, const LayerDesc &desc);
void RemoveLayer(Room &room, u32 index);
u32 MoveLayer(Room &room, u32 index, i32 delta); // delta -1 moves towards the front, +1 towards the back
const Layer *GetBaseLayer(const Room &room);
float2 LayerSize(const Layer &layer);
float4 RoomOuterBounds(const Room &room);
float4 RoomInnerBounds(const Room &room);
void UpdateRoomBounds(Room &room); // Call after anything other than a cell edit changes which layers count
void UpdateLayerBounds(Layer &layer);
f32 LayerDepth(const Layer &layer);
void UpdateLayerTransforms(Room &room);
f32 GameCameraDistance();
f32 DepthScale(f32 depth, f32 referenceDepth = 0.0f); // Sizes things at depth to look as they would at referenceDepth
Room &GetLayerRoom(Layer &layer);
ID FitLayerToRoom(ID layerId, ID roomId);
void MoveRoom(Room &room, int2 delta); // Moves its entities too
ID FindRoomAt(const Scene &scene, float2 worldPos);
ID CreateRoom(Engine &engine);
ID CreateRoom(Engine &engine, const RoomDesc &desc);
ID CreateRoom(Engine &engine, const BinRoom &binRoom);
void SetDefaultRoom(Engine &engine, ID roomId);
void RemoveRoom(Engine &engine, ID roomId);
Activity GetRoomActivity(const Engine &engine, ID roomId);
void UpdateEntityActivity(Engine &engine);

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Game
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Game loop

void GameBeginFrame(Engine &engine, const Host &host);
void GameApplyStop(Engine &engine);
void GameApplyStart(Engine &engine);
void GameLoop(Engine &engine, const Host &host);
bool GameStart(Engine &engine);
bool GameStop(Engine &engine);
ID CurrentRoomId(const Game &game);
void RoomRequest(Game &game, RoomRequestType type, ID roomId, const Transition &transition = {});

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Render
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Immediate draw

void DrawSprite(ID spriteId, float2 worldPos, float4 pcolor);
void DrawBox(float2 pos, float2 size, float4 color);
void DrawBox(float3 pos, float2 size, float4 color);
void DrawBoxOutline(float2 pos, float2 size, float4 color);


////////////////////////////////////////////////////////////////////////
// Camera math

float3 UpDirectionFromAngles(const float2 &angles);
float3 ForwardDirectionFromAngles(const float2 &angles);
float3 RightDirectionFromAngles(const float2 &angles);
float4x4 ViewMatrixFromCamera(const Camera &camera);
float4 GetCameraViewRect(const Camera &camera, f32 ar, f32 z);
f32 GetSceneAspectRatio(const Graphics &gfx);
bool Intersects(float2 aMin, float2 aMax, float2 bMin, float2 bMax);


////////////////////////////////////////////////////////////////////////
// Frame rendering

void PrepareScene(Engine &engine);
bool RenderGraphics(Engine &engine);

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Data
////////////////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////
// Data arena state

bool DataArenaPop(Engine &engine);

////////////////////////////////////////////////////////////////////////
// Package

#define PACKAGE_FILENAME "assets.dat"

void PackageOpen(Engine &engine, const char *filepath);
void PackageLoad(Engine &engine);
void PackageClose(Engine &engine);

#if USE_DATA_BUILD
////////////////////////////////////////////////////////////////////////
// Shaders

bool CompileModifiedShaders();

////////////////////////////////////////////////////////////////////////
// Text scenes

bool SceneLoadTxt(Engine &engine, const char *filepath);
bool SceneSaveTxt(Engine &engine, const char *filepath);
void SceneRequestLoadTxt(Engine &engine, const char *filepath);

////////////////////////////////////////////////////////////////////////
// Package build

bool PackageBuild(Engine &engine, const char *txtFilepath, const char *packageFilepath);
#endif // USE_DATA_BUILD

////////////////////////////////////////////////////////////////////////////////////////////////////
// FUNCTIONS: Localization
////////////////////////////////////////////////////////////////////////////////////////////////////

void LocalizationSetLanguage(Localization &loc, Language lang);
void LocalizationApplyChanges(Engine &engine, const Host &host);

#endif // ENGINE_H
