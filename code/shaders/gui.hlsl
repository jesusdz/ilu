#include "globals.hlsl"

struct VertexInput
{
	float3 position : POSITION;
	float2 texCoord : TEXCOORD0;
	float4 color : COLOR0;
	float intensity : TEXCOORD1;
};

struct VertexOutput
{
	float4 position : SV_Position;
	float2 texCoord : TEXCOORD0;
	float4 color : COLOR0;
	float intensity : TEXCOORD1;
};

VertexOutput VSWorld(VertexInput IN)
{
	VertexOutput OUT;
	OUT.position = mul(globals.cameraProj, mul(globals.cameraView, float4(IN.position, 1.0)));
	OUT.texCoord = IN.texCoord;
	OUT.color = IN.color;
	OUT.intensity = IN.intensity;
	return OUT;
}

VertexOutput VSScreen(VertexInput IN)
{
	VertexOutput OUT;
	OUT.position = mul(globals.guiScreenProj, float4(IN.position.xy, 0.0, 1.0));
	OUT.texCoord = IN.texCoord;
	OUT.color = IN.color;
	OUT.intensity = IN.intensity;
	return OUT;
}

struct PixelInput
{
	float2 texCoord : TEXCOORD0;
	float4 color : COLOR0;
	float intensity : TEXCOORD1;
};

struct PixelOutput
{
	float4 color;
};

SamplerState guiSampler : REGISTER_S(3, 0);
Texture2D<float4> guiTexture : REGISTER_T(3, 1);

PixelOutput PSMain(PixelInput IN) : SV_Target
{
	PixelOutput OUT = (PixelOutput)0;
	OUT.color = IN.color * guiTexture.Sample(guiSampler, IN.texCoord);
	OUT.color.rgb *= IN.intensity;
	return OUT;
}
