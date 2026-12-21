

#define LIGHT_TILE_SIZE 16
#define MAX_VISIBLE_LIGHTS 128
#define MAX_LIGHT_GRID_WIDTH 256
#define MAX_LIGHT_GRID_HEIGHT 160
#define MAX_LIGHT_GRID_CELLS (MAX_LIGHT_GRID_WIDTH * MAX_LIGHT_GRID_HEIGHT)
#define LIGHT_CELL_STRIDE 16

// Must match the ProjectionType enum in graphics.h
#define PROJECTION_PERSPECTIVE 0
#define PROJECTION_ORTHOGRAPHIC 1

struct Globals
{
	float4x4 cameraView;
	float4x4 cameraViewInv;
	float4x4 cameraProj;
	float4x4 display2dProj;
	float4x4 guiScreenProj;
	float4 cameraFrustumTopLeft;
	float4 cameraFrustumBottomRight;
	float4x4 sunView;
	float4x4 sunProj;
	float4 sunDir;
	float4 eyePosition;
	float4 ambientLight;

	float4 fadeColor;

	float shadowmapDepthBias;
	float time;
	uint2 lightGridSize;

	uint2 sceneResolution;
	int2 mousePosition;
	uint lightCount;
	uint projectionType;
	uint selectedEntity;
};

struct SEntity
{
	float4x4 world;
	uint spriteIndex;
	// Add SSpriteComponent (potentially)
	uint frame;
	bool flipX;
};

struct SSpriteData
{
	float2 uvOffset;
	float2 uvSize;
	float2 worldSize;
	float2 worldOrigin;
};

struct SLayerData
{
	float2 origin;
	float scale;
	float z;
};

struct STexQuad
{
	float2 uvOffset;
	float2 uvSize;
	float2 right;
	float2 up;
	float3 origin;
	uint entityIndex;
};

struct STileData
{
	uint cell;   // Signed 16-bit x (low) and y (high), world cells before the layer transform
	uint packed; // spriteIndex: bits 0-15, layerIndex: 16-23, frame: 24-31
};

#define TILE_PACK_CELL(x, y)              ((uint(x) & 0xFFFF) | (uint(y) << 16))
#define TILE_UNPACK_CELL(cell)            int2(int((cell) << 16) >> 16, int(cell) >> 16)
#define TILE_PACK(spriteIndex, layerIndex, frame) (uint(spriteIndex) | (uint(layerIndex) << 16) | (uint(frame) << 24))
#define TILE_UNPACK_SPRITE_INDEX(packed)  ((packed) & 0xFFFF)
#define TILE_UNPACK_LAYER_INDEX(packed)   (((packed) >> 16) & 0xFF)
#define TILE_UNPACK_FRAME(packed)         ((packed) >> 24)

struct SMaterial
{
	float uvScale;
};


struct SLight
{
	float3 positionWs;
	float radius;
	float3 color;
	float intensity;
};
