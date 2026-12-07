#include "defines.hlsl"
#include "globals.hlsl"
#include "lighting.hlsl"

Texture2D<float4> spriteTexture : REGISTER_T(2, 0);

struct VertexInput
{
	float3 position : POSITION;
	float3 normal   : NORMAL0;
	float2 texCoord : TEXCOORD0;
};

struct Interpolators
{
	float4 position : SV_Position;
	float2 texCoord : TEXCOORD0;
	nointerpolation float4 uvRect : TEXCOORD1;
	float depth : POSITION0;
	float3 positionWs : POSITION1;
	float3 normalWs : NORMAL0;
#if USE_ENTITY_SELECTION
	nointerpolation bool isSelected : POSITION2;
#endif
};

typedef Interpolators VertexOutput;
typedef Interpolators PixelInput;

uint EntityId(uint entityHandle)
{
	return entityHandle>>16;
}

VertexOutput VSMain(VertexInput IN, uint instanceID : SV_InstanceID)
{
	VertexOutput OUT;

	float2 texCoord = IN.texCoord;

#if USE_TILE_RENDERING

	uint tileIndex = instanceID;
	STileData tile = tileData.Load<STileData>(tileIndex * sizeof(STileData));
	uint spriteIndex = TILE_UNPACK_SPRITE_INDEX(tile.packed);
	uint layerIndex = TILE_UNPACK_LAYER_INDEX(tile.packed);
	uint frame = TILE_UNPACK_FRAME(tile.packed);
	int2 cell = TILE_UNPACK_CELL(tile.cell);
	SLayerData layer = layerData.Load<SLayerData>(layerIndex * sizeof(SLayerData));
	SSpriteData sprite = spriteData.Load<SSpriteData>(spriteIndex * sizeof(SSpriteData));
	float3 posOs = float3(IN.position.xy * sprite.worldSize * layer.scale, IN.position.z);
	float3 disp = float3(layer.origin + layer.scale * float2(cell), layer.z);
	float4 posWs = float4(posOs + disp, 1.0);
	float3 normalWs = IN.normal;

	float2 uvOffset = sprite.uvOffset + float2(frame * sprite.uvSize.x, 0.0);
	float2 uvSize = sprite.uvSize;

#elif USE_ENTITY_RENDERING

	uint entityIndex = EntityId(instanceID);
	SEntity entityData = entities.Load<SEntity>(entityIndex * sizeof(SEntity));
	SSpriteData sprite = spriteData.Load<SSpriteData>(entityData.spriteIndex * sizeof(SSpriteData));
	float3 posOs = float3(IN.position.xy * sprite.worldSize - sprite.worldOrigin, IN.position.z);
	float4 posWs = mul(entityData.world, float4(posOs, 1.0));
	float3 normalWs = mul(entityData.world, float4(IN.normal, 0.0)).xyz;
	uint frame = entityData.frame;

	float2 uvOffset = sprite.uvOffset + float2(frame * sprite.uvSize.x, 0.0);
	float2 uvSize = sprite.uvSize;

	if (entityData.flipX)
		texCoord.x = 1.0 - texCoord.x;

#if USE_ENTITY_SELECTION
	OUT.isSelected = instanceID == globals.selectedEntity;
#endif

#elif USE_QUAD_RENDERING

	STexQuad quad = texQuads.Load<STexQuad>(instanceID * sizeof(STexQuad));
	float4 posWs = float4(quad.origin + IN.position.x * float3(quad.right, 0.0) + IN.position.y * float3(quad.up, 
	0.0), 1.0);
	float3 normalWs = IN.normal;

	float2 uvOffset = quad.uvOffset;
	float2 uvSize = quad.uvSize;

#if USE_ENTITY_SELECTION
	OUT.isSelected = false;
#endif

#else
#error "Need to specify the type of geometry being rendered"
#endif

	OUT.position = mul(globals.cameraProj, mul(globals.cameraView, posWs));
	OUT.texCoord = uvOffset + texCoord * uvSize;
	OUT.uvRect = float4(uvOffset, uvOffset + uvSize);
	OUT.depth = posWs.z;
	OUT.positionWs = posWs.xyz;
	OUT.normalWs = normalWs;

	return OUT;
}

float4 PSMain(PixelInput IN) : SV_Target
{
	float2 texSize;
	spriteTexture.GetDimensions(texSize.x, texSize.y);
	const float2 halfTexel = 0.5 / texSize;
	const float2 texCoord = clamp(IN.texCoord, IN.uvRect.xy + halfTexel, IN.uvRect.zw - halfTexel);

	float4 albedo = spriteTexture.Sample(pointSampler, texCoord);

	if (albedo.a == 0.0)
		discard;

	const float3 N = normalize(IN.normalWs);
	const float3 lighting = globals.ambientLight.rgb + AccumulateLights2D(IN.positionWs, N, IN.position);
	albedo.rgb *= lighting;

#if USE_ENTITY_SELECTION
	if (IN.isSelected)
	{
		float3 orange = float3(1.0, 0.7, 0.0);
		albedo.rgb = lerp(albedo.rgb, orange, sin(globals.time * 2.0) * 0.1f + 0.2f);
	}
#endif

	return albedo;
}
