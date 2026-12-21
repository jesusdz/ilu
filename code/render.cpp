static constexpr float4 ColorWhite = { 1.0f, 1.0f, 1.0f, 1.0f };
static constexpr float4 ColorBlack = { 0.0f, 0.0f, 0.0f, 0.0f };
static constexpr float4 ColorRed = { 1.0f, 0.0f, 0.0f, 1.0f };
static constexpr float4 ColorGreen = { 0.0f, 1.0f, 0.0f, 1.0f };
static constexpr float4 ColorBlue = { 0.0f, 0.0f, 1.0f, 1.0f };
static constexpr float4 ColorOrange = { 1.0f, 0.5f, 0.0f, 1.0f };


#define PROFILE_GFX_BLOCK(Name) \
	PROFILE_BLOCK(Name); \
	PROFILE_GPU_BLOCK(commandList, Name);

#define RENDER_BLOCK(Name) \
	PROFILE_GFX_BLOCK(Name); \
	DEBUG_GFX_BLOCK(commandList, Name);


////////////////////////////////////////////////////////////////////////
// Immediate draw

static void GuiAppendBatch(Graphics &gfx, Image image, DrawSpace space, u32 vertexCount)
{
	if ( gfx.guiBatchCount > 0 )
	{
		DrawBatch &lastBatch = gfx.guiBatches[gfx.guiBatchCount - 1];
		if ( lastBatch.image == image && lastBatch.space == space )
		{
			lastBatch.vertexCount += vertexCount;
			return;
		}
	}

	ASSERT( gfx.guiBatchCount < MAX_GUI_BATCHES );
	DrawBatch &batch = gfx.guiBatches[gfx.guiBatchCount++];
	batch.image = image;
	batch.vertexIndex = gfx.guiVertexCount - vertexCount;
	batch.vertexCount = vertexCount;
	batch.space = space;
}

static void DrawImage(Image image, float2 uvPos, float2 uvSize, float2 worldPos, float2 worldSize, float4 color)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	ASSERT( gfx.guiVertexCount + 6 <= MAX_GUI_VERTICES );

	const rgba rgbaColor = Rgba(color);
	GuiVertex *v = gfx.guiVerticesCPU + gfx.guiVertexCount;
	v[0] = GuiVertex{ Float3(worldPos + float2{0, 0}, 0.0f),                     uvPos + float2{0, uvSize.y}, rgbaColor, 1.0f };
	v[1] = GuiVertex{ Float3(worldPos + float2{worldSize.x, worldSize.y}, 0.0f), uvPos + float2{uvSize.x, 0}, rgbaColor, 1.0f };
	v[2] = GuiVertex{ Float3(worldPos + float2{0, worldSize.y}, 0.0f),           uvPos,                       rgbaColor, 1.0f };
	v[3] = GuiVertex{ Float3(worldPos + float2{0, 0}, 0.0f),                     uvPos + float2{0, uvSize.y}, rgbaColor, 1.0f };
	v[4] = GuiVertex{ Float3(worldPos + float2{worldSize.x, 0}, 0.0f),           uvPos + uvSize,              rgbaColor, 1.0f };
	v[5] = GuiVertex{ Float3(worldPos + float2{worldSize.x, worldSize.y}, 0.0f), uvPos + float2{uvSize.x, 0}, rgbaColor, 1.0f };
	gfx.guiVertexCount += 6;

	GuiAppendBatch(gfx, image, DrawSpace_World, 6);
}

static void DrawImage(Image image, float2 worldPos, float2 worldSize, float4 color)
{
	DrawImage(image, {0, 0}, {1, 1}, worldPos, worldSize, color);
}

static void DrawImage(Image image, float2 uvPos, float2 uvSize, float3 worldPos, float3 right, float3 up, float4 color)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	ASSERT( gfx.guiVertexCount + 6 <= MAX_GUI_VERTICES );

	const rgba rgbaColor = Rgba(color);
	GuiVertex *v = gfx.guiVerticesCPU + gfx.guiVertexCount;
	v[0] = GuiVertex{ worldPos,              uvPos + uvSize * float2{0, 1}, rgbaColor, 1.0f };
	v[1] = GuiVertex{ worldPos + right + up, uvPos + uvSize * float2{1, 0}, rgbaColor, 1.0f };
	v[2] = GuiVertex{ worldPos + up,         uvPos + uvSize * float2{0, 0}, rgbaColor, 1.0f };
	v[3] = GuiVertex{ worldPos,              uvPos + uvSize * float2{0, 1}, rgbaColor, 1.0f };
	v[4] = GuiVertex{ worldPos + right,      uvPos + uvSize * float2{1, 1}, rgbaColor, 1.0f };
	v[5] = GuiVertex{ worldPos + right + up, uvPos + uvSize * float2{1, 0}, rgbaColor, 1.0f };
	gfx.guiVertexCount += 6;

	GuiAppendBatch(gfx, image, DrawSpace_World, 6);
}

static void DrawImage(Image image, float3 worldPos, float3 right, float3 up, float4 color)
{
	constexpr float2 uvPos = {0.0f, 0.0f};
	constexpr float2 uvSize = {1.0f, 1.0f};
	DrawImage(image, uvPos, uvSize, worldPos, right, up, color);
}


void DrawSprite(ID spriteId, float2 worldPos, float4 color)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	const Sprite &sprite = GetSprite(spriteId);
	const Texture &texture = GetTexture(sprite.textureId);

	const float2 uvPos  = { (f32)sprite.pos.x / texture.size.x, (f32)sprite.pos.y / texture.size.y };
	const float2 uvSize = { (f32)sprite.size.x / texture.size.x, (f32)sprite.size.y / texture.size.y };
	const float2 worldSize = float2{ (f32)sprite.size.x, (f32)sprite.size.y } / ART_PIXELS_PER_METER;

	ASSERT( gfx.guiVertexCount + 6 <= MAX_GUI_VERTICES );

	const Image image = GetTextureImage(gfx, sprite.textureId, gfx.pinkImage);
	DrawImage(image, uvPos, uvSize, worldPos, worldSize, color);
}


////////////////////////////////////////////////////////////////////////
// Debug draw

void DrawBox(float3 pos, float2 size, float4 color)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	ASSERT( gfx.guiVertexCount + 6 <= MAX_GUI_VERTICES );
	const rgba c = Rgba(color);
	const float2 uv = {}; // Any UV works here, gfx.whiteImage is a single white pixel.
	GuiVertex *v = gfx.guiVerticesCPU + gfx.guiVertexCount;
	v[0] = GuiVertex{ pos + float3{0, 0, 0}, uv, c, 1.0f };
	v[1] = GuiVertex{ pos + float3{size.x, size.y, 0}, uv, c, 1.0f };
	v[2] = GuiVertex{ pos + float3{0, size.y, 0}, uv, c, 1.0f };
	v[3] = GuiVertex{ pos + float3{0, 0, 0}, uv, c, 1.0f };
	v[4] = GuiVertex{ pos + float3{size.x, 0, 0}, uv, c, 1.0f };
	v[5] = GuiVertex{ pos + float3{size.x, size.y, 0}, uv, c, 1.0f };
	gfx.guiVertexCount += 6;

	GuiAppendBatch(gfx, gfx.whiteImage, DrawSpace_World, 6);
}

void DrawBox(float2 pos, float2 size, float4 color)
{
	DrawBox(Float3(pos, 0.0f), size, color);
}

void DrawBoxOutline(float2 pos, float2 size, float4 color)
{
	constexpr f32 d = 1.0f / ART_PIXELS_PER_METER;
	DrawBox(pos, float2{size.x, d}, color);
	DrawBox(pos, float2{d, size.y}, color);
	DrawBox(pos + dX(size) - float2{d, 0}, float2{d, size.y}, color);
	DrawBox(pos + dY(size) - float2{0, d}, float2{size.x, d}, color);
}


////////////////////////////////////////////////////////////////////////
// Screen GUI

// Art pixels, y down. The projection flips y, so these quads wind the other way round than the
// world ones to stay front-facing.
static void GuiScreenQuad(Image image, float2 uvPos, float2 uvSize, float2 pos, float2 size, float4 color, f32 intensity)
{
	Engine &engine = GetEngine();
	Graphics &gfx = engine.gfx;

	ASSERT( gfx.guiVertexCount + 6 <= MAX_GUI_VERTICES );

	const float2 p0 = Round(pos);
	const float2 p1 = p0 + Round(size);
	const float2 uv0 = uvPos;
	const float2 uv1 = uvPos + uvSize;
	const rgba c = Rgba(color);
	GuiVertex *v = gfx.guiVerticesCPU + gfx.guiVertexCount;
	v[0] = GuiVertex{ float3{p0.x, p0.y, 0}, float2{uv0.x, uv0.y}, c, intensity };
	v[1] = GuiVertex{ float3{p0.x, p1.y, 0}, float2{uv0.x, uv1.y}, c, intensity };
	v[2] = GuiVertex{ float3{p1.x, p1.y, 0}, float2{uv1.x, uv1.y}, c, intensity };
	v[3] = GuiVertex{ float3{p0.x, p0.y, 0}, float2{uv0.x, uv0.y}, c, intensity };
	v[4] = GuiVertex{ float3{p1.x, p1.y, 0}, float2{uv1.x, uv1.y}, c, intensity };
	v[5] = GuiVertex{ float3{p1.x, p0.y, 0}, float2{uv1.x, uv0.y}, c, intensity };
	gfx.guiVertexCount += 6;

	GuiAppendBatch(gfx, image, DrawSpace_Screen, 6);
}

static void GenerateParticles(const Scene &scene, bool is2D, bool interpolate, f32 interpolationAlpha)
{
	PROFILE_BLOCK(GenerateParticles);

	Graphics &gfx = GetEngine().gfx;

	const u32 frameSlot = GetFrameSlot(gpu);
	ParticleVertex *vertices = (ParticleVertex*)GetBufferPtr(gpu, gfx.particleVertexBuffer[frameSlot]);
	DistortionVertex *distortionVertices = (DistortionVertex*)GetBufferPtr(gpu, gfx.distortionVertexBuffer[frameSlot]);
	gfx.particleVertexCount = 0;
	gfx.particleBatchCount = 0;
	gfx.distortionVertexCount = 0;

	static constexpr float2 quadCorners[6] = { {0, 0}, {1, 1}, {0, 1}, {0, 0}, {1, 0}, {1, 1} };

	// Effects outer, particles inner: the quads of an effect are then consecutive and
	// share a texture, one batch per effect instead of one per particle
	for (u32 e = 0; e < scene.particleEffectCount; ++e)
	{
		const ParticleEffect &effect = scene.particleEffects[e];
		if ( !effect.id ) { continue; } // Removed, still waiting for CompactParticleEffects

		const u32 firstVertex = gfx.particleVertexCount;
		const bool distorts = effect.distortion.min != 0.0f || effect.distortion.max != 0.0f;

		for (u32 i = 0; i < scene.particleCount; ++i)
		{
			const Particle &p = scene.particles[i];
			if ( p.effectId != effect.id ) { continue; }

			const f32 t = p.age / p.lifetime;
			const float4 color = Lerp(effect.color.min, effect.color.max, t);
			const f32 intensity = Lerp(effect.intensity.min, effect.intensity.max, t);
			const f32 size = Lerp(effect.size.min, effect.size.max, t);

			// Local-space particles ride along with their emitter
			float3 pos = p.pos;
			if ( p.entityId ) {
				const Entity &emitter = GetEntity(p.entityId);
				pos += interpolate ? Lerp(emitter.prevPosition, emitter.position, interpolationAlpha) : emitter.position;
			}

			//if ( effect.spriteID ) {
			//	DrawSprite(effect.spriteID, pos, color);
			//} else {
				// No sprite assigned: a plain quad, so a new effect still shows something
				const f32 depthScale = is2D ? 1.0f : DepthScale(pos.z);
				const float2 boxSize = (depthScale * size * 2.0f / ART_PIXELS_PER_METER) * float2{1, 1};
				const float3 boxPos = pos + Float3(-0.5f * boxSize, 0.0f);
				const rgba c = Rgba(color);
				ParticleVertex *v = vertices + gfx.particleVertexCount;
				for (u32 k = 0; k < 6; ++k) {
					v[k] = ParticleVertex{ boxPos + Float3(quadCorners[k] * boxSize, 0.0f), quadCorners[k], c, intensity };
				}
				gfx.particleVertexCount += 6;
			//}

			if ( distorts )
			{
				const f32 strength = Lerp(effect.distortion.min, effect.distortion.max, t);
				DistortionVertex *v = distortionVertices + gfx.distortionVertexCount;
				for (u32 k = 0; k < 6; ++k) {
					v[k] = DistortionVertex{ boxPos + Float3(quadCorners[k] * boxSize, 0.0f), quadCorners[k], strength };
				}
				gfx.distortionVertexCount += 6;
			}
		}

		const u32 vertexCount = gfx.particleVertexCount - firstVertex;

		if ( vertexCount > 0 )
		{
			ASSERT( gfx.particleBatchCount < MAX_PARTICLE_BATCHES );
			gfx.particleBatches[gfx.particleBatchCount++] = {
				.image = gfx.whiteImage,
				.vertexIndex = firstVertex,
				.vertexCount = vertexCount,
			};
		}
	}
}


struct TexQuadBatch
{
	u32 firstQuad;
	u32 quadCount;
	Image image;
};

struct TexQuadList
{
	STexQuad *quads;
	u32 count;
	TexQuadBatch *batches;
	u32 batchCount;
};

static void PushTexQuad(TexQuadList &list, Image image, const STexQuad &quad)
{
	if ( list.count >= MAX_TEX_QUADS ) {
		return;
	}

	TexQuadBatch *batch = list.batchCount > 0 ? &list.batches[list.batchCount - 1] : nullptr;
	if ( !batch || batch->image != image )
	{
		batch = &list.batches[list.batchCount++];
		*batch = { .firstQuad = list.count, .quadCount = 0, .image = image };
	}

	list.quads[list.count++] = quad;
	batch->quadCount++;
}

static void PushRopeSegment(TexQuadList &list, Image image, float2 uvPos, float2 uvSize, float2 top, float2 bottom, f32 z, f32 width)
{
	const float2 up = top - bottom;
	const f32 length = Length(up);
	if ( length <= 0.0f ) {
		return;
	}
	const float2 right = (width / length) * float2{ up.y, -up.x };

	const STexQuad quad = {
		.uvOffset = uvPos,
		.uvSize = uvSize,
		.right = right,
		.up = up,
		.origin = Float3(bottom - 0.5f * right, z),
		.entityIndex = 0,
	};
	PushTexQuad(list, image, quad);
}

static void GenerateRopes(const Scene &scene, TexQuadList &texQuads, bool interpolate, f32 interpolationAlpha)
{
	Graphics &gfx = GetEngine().gfx;

	constexpr f32 kLineWidth = 2.0f / ART_PIXELS_PER_METER;

	const u32 ropeCount = scene.componentPools[ComponentType_Rope].count;
	for (u32 i = 0; i < ropeCount; ++i)
	{
		const RopeComponent &rope = scene.ropeComponents[i];
		const Entity &entity = GetEntity(rope.entityId);
		if ( !entity.visible || entity.activity != Activity_Active ) { continue; }

		Image image = gfx.whiteImage;
		float2 uvPos = { 0.0f, 0.0f };
		float2 uvSize = { 1.0f, 1.0f };
		f32 width = kLineWidth;

		if ( rope.spriteId )
		{
			const Sprite &sprite = GetSprite(rope.spriteId);
			const Texture &texture = GetTexture(sprite.textureId);
			image = GetTextureImage(gfx, sprite.textureId, gfx.pinkImage);
			uvPos = { (f32)sprite.pos.x / texture.size.x, (f32)sprite.pos.y / texture.size.y };
			uvSize = { (f32)sprite.size.x / texture.size.x, (f32)sprite.size.y / texture.size.y };
			width = (f32)sprite.size.x / ART_PIXELS_PER_METER;
		}

		const bool spriteSpansRope = rope.spriteId && !rope.spritePerSegment && rope.nodeCount > 1;
		if ( spriteSpansRope ) {
			uvSize.y /= (f32)(rope.nodeCount - 1);
		}

		float2 a = interpolate ? Lerp(rope.prevNodes[0], rope.nodes[0], interpolationAlpha) : rope.nodes[0];
		for (u32 k = 1; k < rope.nodeCount; ++k)
		{
			const float2 b = interpolate ? Lerp(rope.prevNodes[k], rope.nodes[k], interpolationAlpha) : rope.nodes[k];
			const float2 segmentUvPos = spriteSpansRope ? float2{ uvPos.x, uvPos.y + (k - 1) * uvSize.y } : uvPos;
			PushRopeSegment(texQuads, image, segmentUvPos, uvSize, a, b, entity.position.z, width);
			a = b;
		}
	}
}

float3 UpDirectionFromAngles(const float2 &angles)
{
	const f32 yaw = angles.x;
	const f32 pitch = angles.y;
	const float3 up = { Sin(yaw)*Sin(pitch), Cos(pitch), Cos(yaw)*Sin(pitch) };
	return up;
}

float3 ForwardDirectionFromAngles(const float2 &angles)
{
	const f32 yaw = angles.x;
	const f32 pitch = angles.y;
	const float3 forward = { -Sin(yaw)*Cos(pitch), Sin(pitch), -Cos(yaw)*Cos(pitch) };
	return forward;
}

float3 RightDirectionFromAngles(const float2 &angles)
{
	const f32 yaw = angles.x;
	const float3 right = { Cos(yaw), 0.0f, -Sin(yaw) };
	return right;
}

float4x4 ViewMatrixFromCamera(const Camera &camera)
{
	const float3 forward = ForwardDirectionFromAngles(camera.orientation);
	const float3 vrp = Add(camera.position, forward);
	constexpr float3 up = {0, 1, 0};
	const float4x4 res = LookAt(vrp, camera.position, up);
	return res;
}


struct Plane
{
	float3 normal; // Orientation of the plane
	float3 point; // Point in the plane
	//float distance; // Distance from the origin to the nearest point in the plane
};

struct FrustumPlanes
{
	Plane planes[6];
};

static FrustumPlanes FrustumPlanesFromCamera(float3 cameraPosition, float3 cameraForward, float zNear, float zFar, float fovy, float aspect)
{
	const float3 up = Float3(0.0f, 1.0f, 0.0f);
	const float3 cameraRight = Normalize(Cross(cameraForward, up));
	const float3 cameraUp = Normalize(Cross(cameraRight, cameraForward));

    const float farHalfY = zFar * Tan(0.5f * fovy * ToRadians);
    const float farHalfX = farHalfY * aspect;
	const float3 farRight = Mul(cameraRight, farHalfX);
	const float3 farLeft = Negate(farRight);
	const float3 farTop = Mul(cameraUp, farHalfY);
	const float3 farBot = Negate(farTop);
	const float3 farForward = Mul(cameraForward, zFar);

	const float3 topLeft = Add(Add(farForward, farLeft), farTop);
	const float3 topRight = Add(Add(farForward, farRight), farTop);
	const float3 botLeft = Add(Add(farForward, farLeft), farBot);
	const float3 botRight = Add(Add(farForward, farRight), farBot);

	const float3 topFaceNormal = Normalize(Cross(topLeft, topRight));
	const float3 botFaceNormal = Normalize(Cross(botRight, botLeft));
	const float3 rightFaceNormal = Normalize(Cross(topRight, botRight));
	const float3 leftFaceNormal = Normalize(Cross(botLeft, topLeft));
	const float3 farFaceNormal = Negate(cameraForward);
	const float3 nearFaceNormal = cameraForward;

	const float3 topFacePoint = cameraPosition;
	const float3 botFacePoint = cameraPosition;
	const float3 rightFacePoint = cameraPosition;
	const float3 leftFacePoint = cameraPosition;
	const float3 farFacePoint = Add(cameraPosition, Mul(cameraForward, zFar));
	const float3 nearFacePoint = Add(cameraPosition, Mul(cameraForward, zNear));

	const FrustumPlanes frustumPlanes = {
		.planes = {
			{ .normal = rightFaceNormal, .point = rightFacePoint },
			{ .normal = leftFaceNormal, .point = leftFacePoint },
			{ .normal = topFaceNormal, .point = topFacePoint },
			{ .normal = botFaceNormal, .point = botFacePoint },
			{ .normal = nearFaceNormal, .point = nearFacePoint },
			{ .normal = farFaceNormal, .point = farFacePoint },
		},
	};
    return frustumPlanes;
}


static bool PointIsInFrontOfPlane(float3 point, const Plane &plane)
{
	const float3 dir = FromTo(plane.point, point);
	const float dotResult = Dot(plane.normal, dir);
	return dotResult >= 0.0f;
}

static bool PointsAreInFrustum(const float3 *points, u32 pointCount, const FrustumPlanes &frustum)
{
	bool entityIsBehindPlane = false;
	for (u32 j = 0; j < ARRAY_COUNT(frustum.planes); ++j)
	{
		entityIsBehindPlane = true;
		for (u32 i = 0; i < pointCount; ++i)
		{
			if (PointIsInFrontOfPlane(points[i], frustum.planes[j]))
			{
				entityIsBehindPlane = false;
				break;
			}
		}
		if (entityIsBehindPlane)
		{
			break;
		}
	}
	return !entityIsBehindPlane;
}

static void GetSpriteBounds(const Sprite &sprite, float2 bounds[4])
{
	const float2 size = float2{(f32)sprite.size.x, (f32)sprite.size.y} / ART_PIXELS_PER_METER;
	const float2 origin = Float2(sprite.origin) / ART_PIXELS_PER_METER;
	bounds[0] = float2{ 0, 0 } - origin;
	bounds[1] = float2{ size.x, 0 } - origin;
	bounds[3] = float2{ 0, size.y } - origin;
	bounds[2] = float2{ size.x, size.y } - origin;
}

static bool EntityIsInFrustum3D(const Entity &entity, ID spriteId, const FrustumPlanes &frustum)
{
	bool entityIsInFrustum = false;

	float3 points[8] = {};
	u32 pointCount = 0;

	if (spriteId)
	{
		const Sprite &sprite = GetSprite(spriteId);
		float2 sbounds[4] = {};
		GetSpriteBounds(sprite, sbounds);

		for (u32 i = 0; i < ARRAY_COUNT(sbounds); ++i) {
			points[pointCount++] = Add(entity.position, Float3(sbounds[i], 0.0f));
		}
	}
	else
	{
		float x = 0.5f * entity.scale;
		float y = 0.5f * entity.scale;
		const float z = 0.5f * entity.scale;

		points[pointCount++] = Add(entity.position, Float3(-x,-y,-z));
		points[pointCount++] = Add(entity.position, Float3( x,-y,-z));
		points[pointCount++] = Add(entity.position, Float3(-x, y,-z));
		points[pointCount++] = Add(entity.position, Float3( x, y,-z));
		points[pointCount++] = Add(entity.position, Float3(-x,-y, z));
		points[pointCount++] = Add(entity.position, Float3( x,-y, z));
		points[pointCount++] = Add(entity.position, Float3(-x, y, z));
		points[pointCount++] = Add(entity.position, Float3( x, y, z));
	}

	entityIsInFrustum = PointsAreInFrustum(points, pointCount, frustum);

	return entityIsInFrustum;
}

static float4 GetOrthographicCameraMinMaxRect(const Camera &camera, f32 ar)
{
	const f32 height = camera.height;
	const float2 halfExtent = { height*ar, height };
	const float2 rectMin = { camera.position.x - halfExtent.x, camera.position.y - halfExtent.y };
	const float2 rectMax = { camera.position.x + halfExtent.x, camera.position.y + halfExtent.y };
	const float4 minMaxRect = { .xy = rectMin, .zw =  rectMax };
	return minMaxRect;
}

float4 GetCameraViewRect(const Camera &camera, f32 ar, f32 z)
{
	if (camera.projectionType == ProjectionOrthographic) {
		return GetOrthographicCameraMinMaxRect(camera, ar);
	}

	// Assumes the camera looks down -z, as the game camera does.
	const f32 distance = camera.position.z - z;
	const f32 halfHeight = distance * Tan(0.5f * camera.fovy * ToRadians);
	const float2 halfExtent = { halfHeight * ar, halfHeight };
	const float4 minMaxRect = { .xy = camera.position.xy - halfExtent, .zw = camera.position.xy + halfExtent };
	return minMaxRect;
}

bool Intersects(float2 aMin, float2 aMax, float2 bMin, float2 bMax)
{
	const bool outsideX = aMax.x < bMin.x || aMin.x > bMax.x;
	const bool outsideY = aMax.y < bMin.y || aMin.y > bMax.y;
	return !(outsideX || outsideY);
}

static bool EntityIsInFrustum2D(const Entity &entity, ID spriteId, float2 rectMin, float2 rectMax)
{
	float2 halfSize = { 0.5f * entity.scale, 0.5f * entity.scale };
	float2 origin = { 0.0f, 0.0f };

	if (spriteId)
	{
		const Sprite &sprite = GetSprite(spriteId);
		halfSize = 0.5f * float2{(f32)sprite.size.x, (f32)sprite.size.y} / ART_PIXELS_PER_METER;
		origin = Float2(sprite.origin) / ART_PIXELS_PER_METER;
	}

	const float2 entityMin = entity.position.xy - origin;// { entity.position.x - halfSize.x, entity.position.y - halfSize.y };
	const float2 entityMax = entityMin + 2.0f * halfSize;//{ entity.position.x + halfSize.x, entity.position.y + halfSize.y };

	return Intersects(entityMin, entityMax, rectMin, rectMax);
}


f32 GetSceneAspectRatio(const Graphics &gfx)
{
	const uint2 sceneSize = gfx.renderTargets.sceneSize;
	const f32 ar = (f32) sceneSize.x / sceneSize.y;
	return ar;
}

static float2 GetRoomScrollRatio(const float2 &cameraPos, const float2 &roomMin, const float2 &roomSizeWorld, const float2 &viewportSizeWorld)
{
	const float2 viewMin = cameraPos - 0.5f * viewportSizeWorld - roomMin;
	const float2 travel = roomSizeWorld - viewportSizeWorld;
	float2 ratio = { 0.5f, 0.5f };
	if (travel.x > 0.0f) ratio.x = Clamp(viewMin.x / travel.x, 0.0f, 1.0f);
	if (travel.y > 0.0f) ratio.y = Clamp(viewMin.y / travel.y, 0.0f, 1.0f);
	return ratio;
}

static float2 GetParallaxOffset(const float2 &scrollRatio, const uint2 &baseLayerSize, const uint2 &layerSize, const float2 &viewportSizeWorld)
{
	const float2 maxSlack = Max(Float2(baseLayerSize) - viewportSizeWorld, float2{0.0f, 0.0f});
	const float2 slack = Min(Max(Float2(baseLayerSize) - Float2(layerSize), float2{0.0f, 0.0f}), maxSlack);
	const float2 offset = scrollRatio * slack;
	constexpr f32 pixelSize = 1.0f / ART_PIXELS_PER_METER;
	return pixelSize * Floor(offset / pixelSize);
}

static float2 SnapToPixel(float2 pos, f32 pixelSize)
{
	return { Round(pos.x / pixelSize) * pixelSize, Round(pos.y / pixelSize) * pixelSize };
}

// What a sprite layer covers in world units. The layer's own bounds will not do for
// fitting it to the view: they are rounded out to whole chunks, and a sprite can be
// larger than the cell it sits in.
static bool GetLayerSpriteBounds(const Room &room, const Layer &layer, float2 &min, float2 &size)
{
	bool any = false;
	float2 max = {};
	for (u32 i = 0; i < ARRAY_COUNT(layer.cells.chunks); ++i)
	{
		for (const CellChunk *chunk = layer.cells.chunks[i]; chunk; chunk = chunk->next)
		{
			for (i32 y = 0; y < CELL_CHUNK_SIZE; ++y)
			{
				for (i32 x = 0; x < CELL_CHUNK_SIZE; ++x)
				{
					const ID spriteId = chunk->cells[x][y].spriteId;
					if (!spriteId) {
						continue;
					}
					const Sprite &sprite = GetSprite(spriteId);
					const float2 tileMin = Float2(room.origin + int2{chunk->x + x, chunk->y + y});
					const float2 tileMax = tileMin + float2{(f32)sprite.size.x, (f32)sprite.size.y} / ART_PIXELS_PER_METER;
					min = any ? Min(min, tileMin) : tileMin;
					max = any ? Max(max, tileMax) : tileMax;
					any = true;
				}
			}
		}
	}
	size = max - min;
	return any;
}

static void DrawScreenQuad(Graphics &gfx, CommandList &commandList, f32 rotationDegrees = 0.0f)
{
	const BufferChunk indices = GetIndicesForGeometryType(gfx, GeometryTypeScreen);
	const BufferChunk vertices =
		rotationDegrees == 90.0f  ? gfx.screenTriangleVertices90 :
		rotationDegrees == 180.0f ? gfx.screenTriangleVertices180 :
		rotationDegrees == 270.0f ? gfx.screenTriangleVertices270 :
		GetVerticesForGeometryType(gfx, GeometryTypeScreen);
	const u32 indexCount = indices.size/sizeof(Index);
	const u32 firstIndex = indices.offset/sizeof(Index);
	const i32 firstVertex = vertices.offset/sizeof(Vertex); // assuming all vertices in the buffer are the same
	SetVertexBuffer(commandList, gfx.globalVertexArena.buffer);
	SetIndexBuffer(commandList, gfx.globalIndexArena.buffer);
	DrawIndexed(commandList, indexCount, firstIndex, firstVertex, 0, 1);
}

static void DrawTexturedBatch(Graphics &gfx, CommandList &commandList, BindGroupLayout bindGroupLayout, const DrawBatch &batch)
{
	const BindGroupDesc bindGroupDesc = {
		.layout = bindGroupLayout,
		.bindings = {
			{ .index = 0, .sampler = gfx.pointSampler },
			{ .index = 1, .image = batch.image },
		},
	};
	const BindGroup bindGroup = GetOrCreateDynamicBindGroup(gfx, bindGroupDesc);
	SetBindGroup(commandList, 3, bindGroup);

	Draw(commandList, batch.vertexCount, batch.vertexIndex);
}

static void DrawBloomPass(Graphics &gfx, CommandList &commandList, Framebuffer framebuffer, PipelineIndex pipelineIndex, Image sourceImage)
{
	const u32 frameSlot = GetFrameSlot(gpu);

	BeginRenderPass(commandList, framebuffer);
	SetViewportAndScissor(commandList, GetFramebufferSize(gpu, framebuffer));

	SetPipeline(commandList, gfx.pipelines[pipelineIndex]);
	SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

	const BindGroupDesc bindGroupDesc = {
		.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[pipelineIndex], 3),
		.bindings = {
			{ .index = 0, .sampler = gfx.bloomSampler },
			{ .index = 1, .image = sourceImage },
		},
	};
	const BindGroup bindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);
	SetBindGroup(commandList, 3, bindGroup);

	DrawScreenQuad(gfx, commandList);

	EndRenderPass(commandList);
}

// Where the blit draws the scene on the display: scaled to all of it (editor), or by an integer with black bars
static rect GetSceneViewport(const RenderTargets &renderTargets, uint2 sceneSize, uint2 displaySize)
{
	if ( renderTargets.scaleSceneToDisplay ) {
		return { {0, 0}, displaySize };
	}
	const u32 multiplier = Max(1u, Min(displaySize.x / sceneSize.x, displaySize.y / sceneSize.y));
	const uint2 size = multiplier * sceneSize;
	const int2 pos = { ((i32)displaySize.x - (i32)size.x) / 2, ((i32)displaySize.y - (i32)size.y) / 2 };
	return { Max(pos, int2{0, 0}), size }; // Not negative when the scene is bigger than the display
}

// The swapchain may be pre-rotated and smaller than the window, so the viewport is found unrotated and scaled
float2 WindowToGuiPosition(const Graphics &gfx, const Window &window, float2 windowPos)
{
	float2 guiPos = {};

	const f32 preRotationDegrees = GetSwapchainPreRotation(gpu);
	const bool isPortraitRotation = preRotationDegrees == 90.0f || preRotationDegrees == 270.0f;
	const uint2 swapchainSize = GetSwapchainSize(gpu);
	const uint2 displaySize = isPortraitRotation ? uint2{ swapchainSize.y, swapchainSize.x } : swapchainSize;
	const rect viewport = GetSceneViewport(gfx.renderTargets, gfx.renderTargets.sceneSize, displaySize);

	if ( window.width > 0 && window.height > 0 && viewport.size.x > 0 && viewport.size.y > 0 )
	{
		const float2 displayPos = windowPos * Float2(displaySize) / Float2(uint2{ window.width, window.height });
		const float2 viewportPos = (displayPos - Float2(viewport.pos)) / Float2(viewport.size);
		guiPos = viewportPos * Float2(uint2{ ART_WIDTH, ART_HEIGHT });
	}

	return guiPos;
}

void PrepareScene(Engine &engine)
{
	PROFILE_BLOCK(PrepareScene);

	Scene &scene = engine.scene;
	Graphics &gfx = engine.gfx;

	if ( !gfx.deviceInitialized ) {
		return;
	}

	const bool allowInterpolation = !engine.game.cutInterpolation;
	const bool interpolate = engine.game.runState == GameStateRunning && allowInterpolation;
	const f32 interpolationAlpha = engine.game.accumulatedSeconds / SIMULATE_SECONDS;
	engine.game.cutInterpolation = false;

	Camera camera = gfx.camera;
	if (interpolate) {
		camera.position = Lerp(engine.game.prevCameraPosition, camera.position, interpolationAlpha);
	}

	const bool is2D = camera.projectionType == ProjectionOrthographic;

	// In game mode the scene renders to a low-res target; snap the camera and
	// entity positions to the pixel grid so sprites don't shimmer at sub-pixel
	// offsets. The game keeps its own unsnapped camera, so smooth movements
	// (e.g. lerps) are not affected by this.
	const bool snapToPixelGrid = engine.game.runState == GameStateRunning;
	const f32 pixelSize = 1.0f / gfx.renderTargets.scenePixelsPerMeter;

	if (snapToPixelGrid)
	{
		camera.position.xy = SnapToPixel(camera.position.xy, pixelSize);
	}

	const f32 ar = GetSceneAspectRatio(gfx);

	if (camera.projectionType == ProjectionPerspective)
	{
		// CPU Frustum culling
		const float3 cameraForward = ForwardDirectionFromAngles(camera.orientation);
		const FrustumPlanes frustumPlanes = FrustumPlanesFromCamera(camera.position, cameraForward, camera.znear, camera.zfar, camera.fovy, ar);
		for (u32 i = 0; i < scene.entityCount; ++i)
		{
			Entity &entity = scene.entities[i];
			entity.culled = entity.activity != Activity_Active || !EntityIsInFrustum3D(entity, EntitySpriteId(scene, entity.id), frustumPlanes);
		}
	}
	else
	{
		// CPU Frustum culling
		const float4 cameraMinMaxRect = GetOrthographicCameraMinMaxRect(camera, ar);
		for (u32 i = 0; i < scene.entityCount; ++i)
		{
			Entity &entity = scene.entities[i];
			entity.culled = entity.activity != Activity_Active || !EntityIsInFrustum2D(entity, EntitySpriteId(scene, entity.id), cameraMinMaxRect.xy, cameraMinMaxRect.zw);
		}
	}

	// Layer offset/scale
	for (u32 roomIndex = 0; roomIndex < scene.roomCount; ++roomIndex)
	{
		Room &room = scene.rooms[roomIndex];

		for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
		{
			Layer &layer = room.layers[i];
			layer.renderOffset = is2D ? float2{0.0f, 0.0f} : layer.depthOffset;
			layer.renderScale = is2D ? 1.0f : layer.depthScale;

			if (layer.initialized)
			{
				if ( layer.isBackground )
				{
					if ( engine.game.runState == GameStateRunning)
					{
						float2 contentMin = {};
						float2 contentSize = {};

						if ( GetLayerSpriteBounds(room, layer, contentMin, contentSize) )
						{
							const float4 viewRect = GetCameraViewRect(camera, ar, layer.depth);
							const float2 viewMin = viewRect.xy;
							const float2 viewSize = viewRect.zw - viewRect.xy;
							const float2 layerSize = contentSize;
							const f32 layerScale = Max(viewSize.x / layerSize.x, viewSize.y / layerSize.y);
							const float2 layerOrigin = viewMin + 0.5f * (viewSize - layerScale * layerSize);
							layer.renderOffset = layerOrigin - layerScale * contentMin;
							layer.renderScale = layerScale;
						}
					}
				}
			}
		}
	}

	gfx.viewCamera = camera;
	gfx.viewInterpolate = interpolate;
	gfx.viewInterpolationAlpha = interpolationAlpha;
	const f32 fadeAmount = interpolate
		? Lerp(engine.game.prevTransitionAmount, engine.game.transitionAmount, interpolationAlpha)
		: engine.game.transitionAmount;
	gfx.viewFadeAmount = engine.game.runState == GameStateRunning ? fadeAmount : 0.0f;
}

bool RenderGraphics(Engine &engine)
{
	PROFILE_BLOCK(RenderGraphics);

	Scene &scene = engine.scene;
	Graphics &gfx = engine.gfx;
	Window &window = GetWindow();
#if USE_EDITOR
	Editor &editor = GetEditor();
#endif

	u32 frameSlot = GetFrameSlot(gpu);

	{
		PROFILE_BLOCK(BeginFrame);
		BeginFrame(gpu);
	}

	// Now that BeginFrame waited for this frame slot fences, the timestamps written
	// MAX_FRAMES_IN_FLIGHT frames ago into this same slot can finally be read back
	PROFILE_GPU_RESOLVE(gpu);

#if USE_UI
	{
		PROFILE_BLOCK(UI_FinalizeDrawData);
		UI_FinalizeDrawData(engine.ui);
	}
#endif

	// Display size
	const uint2 displaySize = GetSwapchainSize(gpu);
	const i32 displayWidth = displaySize.x;
	const i32 displayHeight = displaySize.y;

	// Camera setup
	float4x4 inverseViewMatrix = Eye();
	float4x4 projectionMatrix = Eye();
	float4 frustumTopLeft = {};
	float4 frustumBottomRight = {};

	const bool interpolate = gfx.viewInterpolate;
	const f32 interpolationAlpha = gfx.viewInterpolationAlpha;

	Camera camera = gfx.viewCamera;

	const bool is2D = camera.projectionType == ProjectionOrthographic;

	const bool snapToPixelGrid = engine.game.runState == GameStateRunning;
	const f32 pixelSize = 1.0f / gfx.renderTargets.scenePixelsPerMeter;

	const f32 preRotationDegrees = GetSwapchainPreRotation(gpu);
	const f32 ar = GetSceneAspectRatio(gfx);
	const float4 cameraMinMaxRect = GetOrthographicCameraMinMaxRect(camera, ar);

	const float4x4 viewMatrix = ViewMatrixFromCamera(camera);

	if (camera.projectionType == ProjectionPerspective)
	{
		// Calculate camera matrices
		inverseViewMatrix = Float4x4(Transpose(Float3x3(viewMatrix)));
		const float fovy = camera.fovy;
		const float znear = camera.znear;
		const float zfar = camera.zfar;
		const float4x4 perspectiveMatrix = Perspective(fovy, ar, znear, zfar);
		projectionMatrix = perspectiveMatrix;

		// Frustum vectors
		const float hypotenuse  = znear / Cos( 0.5f * fovy * ToRadians );
		const float top = hypotenuse * Sin( 0.5f * fovy * ToRadians );
		const float bottom = -top;
		const float right = top * ar;
		const float left = -right;
		frustumTopLeft = Float4( Float3(left, top, -znear), 0.0f );
		frustumBottomRight = Float4( Float3(right, bottom, -znear), 0.0f );
	}
	else
	{
		const f32 height = camera.height;
		// Calculate camera matrices
		//inverseViewMatrix = Inverse2D(viewMatrix);
		const float4x4 orthographicMatrix = Orthogonal(-height*ar, height*ar, -height, height, camera.znear, camera.zfar);
		projectionMatrix = orthographicMatrix;

		// Frustum vectors
		frustumTopLeft = Float4( Float3(-height*ar, height, 0), 0.0f );
		frustumBottomRight = Float4( Float3(height*ar, -height, 0), 0.0f );
	}

	// Sun matrices
	const float3 sunDirUnnormalized =
		(camera.projectionType == ProjectionPerspective) ?
		Float3(-2.0f, 2.0f, -1.0f) : Float3(0.0f, 0.0f, -1.0f);

	const float4x4 sunRotationMatrix = Rotate(float3{0.0, 1.0, 0.0}, 180.0f);
	const float3 sunDir = Normalize(MulVector(sunRotationMatrix, sunDirUnnormalized));
	const float3 sunPos = Float3(0.0f, 0.0f, 0.0f);
	const float3 sunVrp = Sub(sunPos, sunDir);
	const float3 sunUp = Float3(0.0f, 1.0f, 0.0f);
	const float4x4 sunViewMatrix = LookAt(sunVrp, sunPos, sunUp);
	const float4x4 sunProjMatrix = Orthogonal(-5.0f, 5.0f, -10.0f, 5.0f, -5.0f, 10.0f);

	// Camera UI 2D
	const f32 l = 0.0f;
	const f32 r = (f32) displayWidth;
	const f32 t = 0.0f;
	const f32 b = (f32) displayHeight;
	const f32 n = 0.0f;
	const f32 f = 1.0f;
	const float4x4 display2dProjMatrix = Orthogonal(l, r, b, t, n, f);

#if USE_EDITOR
	const ID selectedEntity = EditorGetSelectedEntity(editor);
	const u32 selectedEntityDrawId = selectedEntity
		? EntityDrawId(scene, selectedEntity) : 0xFFFFFFFF;
#endif

	// Gather visible lights
	const uint2 sceneSize = GetFramebufferSize(gpu, gfx.renderTargets.sceneFramebuffer);
	const uint2 lightGridSize = {
		(sceneSize.x + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE,
		(sceneSize.y + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE,
	};
	ASSERT( lightGridSize.x * lightGridSize.y <= MAX_LIGHT_GRID_CELLS );

	const bool cullLights = camera.projectionType == ProjectionOrthographic;

	SLight lightData[MAX_VISIBLE_LIGHTS];
	u32 lightCount = 0;
	for (u32 i = 0; i < scene.entityCount && lightCount < MAX_VISIBLE_LIGHTS; ++i)
	{
		const Entity &entity = scene.entities[i];

		if ( !entity.visible ) continue;
		if ( entity.activity != Activity_Active ) continue;
		if ( !HasComponents(scene, entity.id, Component_Light) ) continue;

		const LightComponent &light = GetLight(scene, entity.id);

		float3 lightPosition = entity.position;
		f32 lightRadius = light.radius;
		const ID layerId = EntityLayerId(scene, entity.id);
		if (Valid(layerId)) {
			const Layer &layer = GetLayer(layerId);
			lightPosition.z = layer.depth;
			lightPosition.xy = layer.renderScale * lightPosition.xy + layer.renderOffset;
			lightRadius *= layer.renderScale;
		}
		lightPosition.z += light.zOffset;

		if ( cullLights )
		{
			const float2 lightMin = { lightPosition.x - lightRadius, lightPosition.y - lightRadius };
			const float2 lightMax = { lightPosition.x + lightRadius, lightPosition.y + lightRadius };
			if ( !Intersects(lightMin, lightMax, cameraMinMaxRect.xy, cameraMinMaxRect.zw) ) {
				continue;
			}
		}

		lightData[lightCount].positionWs = lightPosition;
		lightData[lightCount].radius = Max(lightRadius, 0.0001f);
		lightData[lightCount].color = light.color;
		lightData[lightCount].intensity = light.intensity;
		lightCount++;
	}

	MemCopy(GetBufferPtr(gpu, gfx.lightBuffer[frameSlot]), lightData, lightCount * sizeof(SLight));

	// Mouse position in scene pixels, read by the editor's ID picking
	const rect sceneViewport = GetSceneViewport(gfx.renderTargets, sceneSize, uint2{(u32)displayWidth, (u32)displayHeight});
	const int2 mouseInViewport = window.mouse.pos - sceneViewport.pos;
	const int2 sceneMousePosition = {
		mouseInViewport.x * (i32)sceneSize.x / (i32)sceneViewport.size.x,
		mouseInViewport.y * (i32)sceneSize.y / (i32)sceneViewport.size.y,
	};

	// Update globals struct
	const Globals globals = {
		.cameraView = viewMatrix,
		.cameraViewInv = inverseViewMatrix,
		.cameraProj = projectionMatrix,
		.display2dProj = display2dProjMatrix, // UI
		.guiScreenProj = Orthogonal(0.0f, (f32)ART_WIDTH, (f32)ART_HEIGHT, 0.0f, 0.0f, 1.0f),
		.cameraFrustumTopLeft = frustumTopLeft,
		.cameraFrustumBottomRight = frustumBottomRight,
		.sunView = sunViewMatrix,
		.sunProj = sunProjMatrix,
		.sunDir = Float4(sunDir, 0.0f),
		.eyePosition = Float4(camera.position, 1.0f),
		.ambientLight = Float4(scene.ambientLight, 1.0f),
		.fadeColor = Float4(engine.game.transition.color.xyz, gfx.viewFadeAmount),
		.shadowmapDepthBias = 0.005,
		.time = engine.time.totalSeconds,
		.lightGridSize = lightGridSize,
		.sceneResolution = GetFramebufferSize(gpu, gfx.renderTargets.sceneFramebuffer),
		.mousePosition = sceneMousePosition,
		.lightCount = lightCount,
		.projectionType = (uint)camera.projectionType,
#if USE_EDITOR
		.selectedEntity = selectedEntityDrawId,
#endif
	};

	// Update globals buffer
	Globals *globalsBufferPtr = (Globals*)GetBufferPtr(gpu, gfx.globalsBuffer[frameSlot]);
	*globalsBufferPtr = globals;

	{
	PROFILE_BLOCK(GenerateSprites);
	// Update sprite data buffer (UV per sprite)
	SSpriteData *spriteDataPtr = (SSpriteData*)GetBufferPtr(gpu, gfx.spriteDataBuffer[frameSlot]);
	for (u32 i = 0; i < scene.spriteCount; ++i)
	{
		const Sprite &sprite = scene.sprites[i];
		const Texture &texture = GetTexture(sprite.textureId);
		{
			const float2 frameUvPos  = { (f32)sprite.pos.x / texture.size.x, (f32)sprite.pos.y / texture.size.y };
			const float2 frameUvSize = { (f32)sprite.size.x / texture.size.x, (f32)sprite.size.y / texture.size.y };
			const float2 worldSize = float2{(f32)sprite.size.x, (f32)sprite.size.y} / ART_PIXELS_PER_METER;
			spriteDataPtr[i].uvOffset    = frameUvPos;
			spriteDataPtr[i].uvSize      = frameUvSize;
			spriteDataPtr[i].worldSize   = worldSize;
			spriteDataPtr[i].worldOrigin = Float2(sprite.origin) / ART_PIXELS_PER_METER;
		}
	}
	}

	GenerateParticles(scene, is2D, interpolate, interpolationAlpha);

	Scratch texQuadScratch(MAX_TEX_QUADS * sizeof(TexQuadBatch));
	TexQuadList texQuads = {
		.quads = (STexQuad*)GetBufferPtr(gpu, gfx.texQuadBuffer[frameSlot]),
		.batches = PushArray(texQuadScratch.arena, TexQuadBatch, MAX_TEX_QUADS),
	};
	GenerateRopes(scene, texQuads, interpolate, interpolationAlpha);

	struct InstanceTileData
	{
		u32 firstTile;
		u32 tileCount;
		Image image;
	};

	// Layer: Update tile data buffer
	const u32 tileScratchSize = MAX_TILES * (sizeof(STileData) + sizeof(InstanceTileData));
	Scratch tileScratch(tileScratchSize);
	STileData *tileData = PushArray(tileScratch.arena, STileData, MAX_TILES);
	InstanceTileData *instanceTileData = PushArray(tileScratch.arena, InstanceTileData, MAX_TILES);
	InstanceTileData *currInstanceTileData = nullptr;
	u32 instanceTileDataCount = 0;

	{
	PROFILE_BLOCK(GenerateTiles);
	const float2 viewportSizeWorld = Float2(GetFramebufferSize(gpu, gfx.renderTargets.sceneFramebuffer)) / gfx.renderTargets.scenePixelsPerMeter;

	const bool parallaxEnabled = is2D && engine.game.runState == GameStateRunning; // The editor shows all layers unshifted

	// Tiles are only culled under the 2D camera: cameraMinMaxRect comes from the orthographic
	// height, which says nothing about what a perspective camera can see.
	const bool cullTiles = camera.projectionType == ProjectionOrthographic;
	const float2 cullMin = cameraMinMaxRect.xy;
	const float2 cullMax = cameraMinMaxRect.zw;

	static_assert(MAX_SPRITES <= 0x10000 && MAX_TILE_LAYERS <= 0x100, "STileData packs sprite and layer indices into 16 and 8 bits");
	SLayerData *layerData = (SLayerData*)GetBufferPtr(gpu, gfx.layerDataBuffer[frameSlot]);
	u32 layerCount = 0;

	u32 tileCount = 0;
	for (u32 roomIndex = 0; roomIndex < scene.roomCount; ++roomIndex)
	{
		Room &room = scene.rooms[roomIndex];

		if ( GetRoomActivity(engine, room.id) != Activity_Active ) continue;

		// We always need a base layer to render a room
		const Layer *baseLayer = GetBaseLayer(room);
		if (!baseLayer) continue;

		const uint2 roomSize = room.size;
		const float2 roomMin = Float2(room.pos);
		const float2 roomMax = roomMin + Float2(roomSize);

		if (cullTiles && !Intersects(roomMin, roomMax, cullMin, cullMax)) {
			continue;
		}

		const float2 scrollRatio = GetRoomScrollRatio(camera.position.xy, roomMin, Float2(roomSize), viewportSizeWorld);

		for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
		{
			Layer &layer = room.layers[i];

			if (layer.initialized && layer.visible && !layer.isCollider && layerCount < MAX_TILE_LAYERS)
			{
				currInstanceTileData = nullptr;

				const float2 parallax = parallaxEnabled && !layer.isBackground ? GetParallaxOffset(scrollRatio, roomSize, layer.size, viewportSizeWorld) : float2{0.0f, 0.0f};
				const f32 layerScale = layer.renderScale;
				const float2 layerOrigin = layer.renderOffset + parallax;

				const u32 layerIndex = layerCount++;
				layerData[layerIndex] = { .origin = layerOrigin, .scale = layerScale, .z = -(float)i };

				// Tiles are emitted row by row across the whole layer, not chunk by chunk:
				// sprites larger than a cell overlap their neighbours, and which one ends
				// up on top must not depend on where the chunk borders fall. Walked in room-local cells.
				const int2 localMin = layer.pos - room.origin;
				const i32 layerMaxX = localMin.x + (i32)layer.size.x;
				const i32 layerMaxY = localMin.y + (i32)layer.size.y;
				for (i32 y = localMin.y; y < layerMaxY; ++y)
				{
					const CellChunk *chunk = nullptr;
					for (i32 x = localMin.x; x < layerMaxX; ++x)
					{
						if (x == localMin.x || (x & (CELL_CHUNK_SIZE - 1)) == 0) {
							chunk = FindCellChunk(layer, int2{x, y});
						}
						if (!chunk) {
							continue;
						}

						const ID spriteId = chunk->cells[x - chunk->x][y - chunk->y].spriteId;
						if (!spriteId || tileCount >= MAX_TILES) {
							continue;
						}

						const Sprite &sprite = GetSprite(spriteId);
						const float2 tileSize = layerScale * float2{(f32)sprite.size.x, (f32)sprite.size.y} / ART_PIXELS_PER_METER;
						const int2 cell = room.origin + int2{x, y};
						const float2 tileMin = layerOrigin + layerScale * Float2(cell);
						const float2 tileMax = tileMin + tileSize;

						// The cell range above is conservative; this trims the cells whose own
						// sprite is smaller than the margin it allowed for.
						if (cullTiles && !Intersects(tileMin, tileMax, cullMin, cullMax)) {
							continue;
						}

						const u32 spriteIndex = GetSpriteIndex(scene, spriteId);
						const u32 frame = sprite.frameCount > 1 ? Min(scene.spriteAnimStates[spriteIndex].currentFrame, 0xFFu) : 0;
						tileData[tileCount].cell = TILE_PACK_CELL(cell.x, cell.y);
						tileData[tileCount].packed = TILE_PACK(spriteIndex, layerIndex, frame);
						tileCount++;

						const Image image = GetTextureImage(gfx, sprite.textureId, gfx.pinkImage);
						if (currInstanceTileData == nullptr || currInstanceTileData->image != image)
						{
							currInstanceTileData = &instanceTileData[instanceTileDataCount++];
							currInstanceTileData->firstTile = tileCount - 1;
							currInstanceTileData->tileCount = 1;
							currInstanceTileData->image = image;
						}
						else
						{
							currInstanceTileData->tileCount++;
						}
					}
				}
			}
		}
	}

	STileData *gpuTileData = (STileData*)GetBufferPtr(gpu, gfx.tileDataBuffer[frameSlot]);
	MemCopy(gpuTileData, tileData, tileCount * sizeof(STileData));
	}

	// Update entity data
	// TODO: This should bappen before culling (or culling should happen after this)
	SEntity *entities = (SEntity*)GetBufferPtr(gpu, gfx.entityBuffer[frameSlot]);
	for (u32 i = 0; i < scene.entityCount; ++i)
	{
		const Entity &entity = scene.entities[i];
		float3 entityScale = Float3(entity.scale);
		float3 entityPosition = interpolate ? Lerp(entity.prevPosition, entity.position, interpolationAlpha) : entity.position;
		const ID layerId = EntityLayerId(scene, entity.id);
		if (Valid(layerId)) {
			const Layer &layer = GetLayer(layerId);
			entityPosition.z = layer.depth;
			entityPosition.xy = layer.renderScale * entityPosition.xy + layer.renderOffset;
			entityScale.x *= layer.renderScale;
			entityScale.y *= layer.renderScale;
		}
		else if (!is2D && HasComponents(scene, entity.id, Component_Sprite)) {
			const f32 depthScale = DepthScale(entityPosition.z);
			entityScale.x *= depthScale;
			entityScale.y *= depthScale;
		}
		if (snapToPixelGrid)
		{
			entityPosition.xy = SnapToPixel(entityPosition.xy, pixelSize);
		}
		const float4x4 worldMatrix = Mul(Translate(entityPosition), Scale(entityScale)); // TODO: Apply also rotation
		entities[i].world = worldMatrix;

		if ( HasComponents(scene, entity.id, Component_Sprite) )
		{
			const SpriteComponent &sprite = GetSprite(scene, entity.id);
			const u32 spriteIndex = sprite.spriteId ? GetSpriteIndex(scene, sprite.spriteId) : 0;
			entities[i].spriteIndex = spriteIndex;
			entities[i].frame = sprite.animFrame;
			entities[i].flipX = sprite.flipX;
		}
	}

	// Update materials
	if (gfx.shouldUpdateMaterials)
	{
		gfx.shouldUpdateMaterials = false;
		UploadMaterialData(gfx);
	}

	// Update bind groups
	const u32 globalBindGroupBit = 1u << frameSlot;
	if (gfx.globalBindGroupUpdateMask & globalBindGroupBit)
	{
		gfx.globalBindGroupUpdateMask &= ~globalBindGroupBit;
		UpdateGlobalBindGroup(gfx, frameSlot);
	}

	if (gfx.shouldUpdateMaterialBindGroups)
	{
		gfx.shouldUpdateMaterialBindGroups = false;
		UpdateMaterialBindGroups(gfx);
	}

	// Reset per-frame bind group allocators
	ResetDynamicBindGroups( gfx );

	// Record commands
	CommandList commandList = BeginCommandList(gpu);

	// Timestamps for this frame (resolved MAX_FRAMES_IN_FLIGHT frames from now)
	PROFILE_GPU_FRAME_BEGIN(commandList);

	#if USE_COMPUTE_TEST
	{

		SetPipeline(commandList, gfx.computeClear);

		const BindGroupDesc bindGroupDesc = {
			.layout = GetPipelineBindGroupLayout(gpu, gfx.computeClear, 0),
			.bindings = {
				{ .index = 0, .bufferView = gfx.computeBufferView },
			},
		};
		const BindGroup bindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);

		SetBindGroup(commandList, 0, bindGroup);

		Dispatch(commandList, 1, 1, 1);
	}
	#endif // USE_COMPUTE_TEST

	const Buffer globalsBuffer = gfx.globalsBuffer[frameSlot];
	const Buffer entityBuffer = gfx.entityBuffer[frameSlot];
	const Buffer vertexBuffer = gfx.globalVertexArena.buffer;
	const Buffer indexBuffer = gfx.globalIndexArena.buffer;

	// Shadow map
	if (camera.projectionType == ProjectionPerspective)
	{
		RENDER_BLOCK(ShadowMap);

		SetClearDepth(commandList, 0, 0.0f);

		const Framebuffer shadowmapFramebuffer = GetShadowmapFramebuffer(gfx);
		BeginRenderPass(commandList, shadowmapFramebuffer);

		const uint2 shadowmapSize = GetFramebufferSize(gpu, shadowmapFramebuffer);
		SetViewportAndScissor(commandList, shadowmapSize);

		SetPipeline(commandList, gfx.pipelines[Pipeline_Shadowmap]);

		SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

		for (u32 entityIndex = 0; entityIndex < scene.entityCount; ++entityIndex)
		{
			const Entity &entity = scene.entities[entityIndex];

			if ( !entity.visible ) continue;

			if ( HasComponents(scene, entity.id, Component_Model) )
			{
				const ModelComponent &model = GetModel(scene, entity.id);

				// Geometry
				SetVertexBuffer(commandList, vertexBuffer);
				SetIndexBuffer(commandList, indexBuffer);

				// Draw!!!
				const u32 indexCount = model.indices.size/sizeof(Index);
				const u32 firstIndex = model.indices.offset/sizeof(Index);
				const i32 firstVertex = model.vertices.offset/sizeof(Vertex); // assuming all vertices in the buffer are the same
				DrawIndexed(commandList, indexCount, firstIndex, firstVertex, EntityDrawId(scene, scene.entities[entityIndex].id), 1);
			}
		}

		EndRenderPass(commandList);
	}

	const Format depthFormat = GetDeviceCaps(gpu).defaultDepthFormat;
	const Image shadowmapImage = gfx.renderTargets.shadowmapImage;
	TransitionImageLayout(commandList, shadowmapImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);

	// Light binning
	{
		RENDER_BLOCK(LightBinning);


		SetPipeline(commandList, gfx.pipelines[Pipeline_LightBinning]);
		SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

		const BindGroupDesc bindGroupDesc = {
			.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_LightBinning], 3),
			.bindings = {
				{ .index = 0, .buffer = gfx.lightGridBuffer[frameSlot] },
			},
		};
		const BindGroup bindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);

		SetBindGroup(commandList, 3, bindGroup);

		Dispatch(commandList, (lightGridSize.x + 7) / 8, (lightGridSize.y + 7) / 8, 1);

		TransitionBufferState(commandList, gfx.lightGridBuffer[frameSlot], BufferStateComputeWrite, BufferStateFragmentRead);
	}

	// Scene
	{
		RENDER_BLOCK(Scene);

		SetClearColorFloat4(commandList, 0, { 0.0f, 0.0f, 0.0f, 0.0f } );
		SetClearDepth(commandList, 1, 0.0f);

		const Framebuffer sceneFramebuffer = gfx.renderTargets.sceneFramebuffer;
		BeginRenderPass(commandList, sceneFramebuffer);

		const uint2 displaySize = GetFramebufferSize(gpu, sceneFramebuffer);
		SetViewportAndScissor(commandList, displaySize);

		// Entities
		{
			RENDER_BLOCK(Entities);

			for (u32 i = 0; i < scene.entityCount; ++i)
			{
				const Entity &entity = scene.entities[i];

				if ( !entity.visible || entity.culled ) continue;

				if ( HasComponents(scene, entity.id, Component_Model) )
				{
					const ModelComponent &model = GetModel(scene, entity.id);

					const ID materialId = model.materialId;
					if ( !materialId ) { continue; }

					const Material &material = GetMaterial(materialId);

					BeginDebugGroup(commandList, material.name, ColorBlack);

					// Pipeline
					SetPipeline(commandList, gfx.pipelines[material.pipelineIndex]);

					// Bind groups
					SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
					SetBindGroup(commandList, 1, gfx.materialBindGroups[GetMaterialIndex(gfx, materialId)]);

					// Geometry
					SetVertexBuffer(commandList, vertexBuffer);
					SetIndexBuffer(commandList, indexBuffer);

					// Draw!!!
					const u32 indexCount = model.indices.size/sizeof(Index);
					const u32 firstIndex = model.indices.offset/sizeof(Index);
					const i32 firstVertex = model.vertices.offset/sizeof(Vertex); // assuming all vertices in the buffer are the same
					DrawIndexed(commandList, indexCount, firstIndex, firstVertex, EntityDrawId(scene, entity.id), 1);

					EndDebugGroup(commandList);
				}
			}
		}

		// Layer tiles
		{
			RENDER_BLOCK(LayerTiles);

			const u32 tileIndexCount = gfx.spriteIndices.size / sizeof(Index);
			const u32 tileFirstIndex = gfx.spriteIndices.offset / sizeof(Index);
			const i32 tileFirstVertex = gfx.spriteVertices.offset / sizeof(Vertex);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Shading2DTile]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetVertexBuffer(commandList, vertexBuffer);
			SetIndexBuffer(commandList, indexBuffer);

			for (u32 i = 0; i < instanceTileDataCount; ++i)
			{
				const InstanceTileData &data = instanceTileData[i];
				const BindGroupDesc textureBindGroupDesc = {
					.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Shading2DTile], 2),
					.bindings = {
						{ .index = 0, .image = data.image },
					},
				};
				const BindGroup textureBindGroup = GetOrCreateDynamicBindGroup(gfx, textureBindGroupDesc);

				SetBindGroup(commandList, 2, textureBindGroup);
				DrawIndexed(commandList, tileIndexCount, tileFirstIndex, tileFirstVertex, data.firstTile, data.tileCount);
			}
		}

		{
			RENDER_BLOCK(Sprites);

			// Sprite entities
			const u32 spriteIndexCount = gfx.spriteIndices.size / sizeof(Index);
			const u32 spriteFirstIndex = gfx.spriteIndices.offset / sizeof(Index);
			const i32 spriteFirstVertex = gfx.spriteVertices.offset / sizeof(Vertex);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Shading2D]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetVertexBuffer(commandList, vertexBuffer);
			SetIndexBuffer(commandList, indexBuffer);

			for (u32 i = 0; i < scene.entityCount; ++i)
			{
				const Entity &entity = scene.entities[i];

				if (!entity.visible || entity.culled) continue;

				const ID spriteId = EntitySpriteId(scene, entity.id);
				ID textureId = {};
				if (spriteId)
					textureId = GetSprite(spriteId).textureId;
				else
					continue;

				const Image image = GetTextureImage(gfx, textureId, gfx.pinkImage);
				const BindGroupDesc textureBindGroupDesc = {
					.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Shading2D], 2),
					.bindings = {
						{ .index = 0, .image = image },
					},
				};
				const BindGroup textureBindGroup = GetOrCreateDynamicBindGroup(gfx, textureBindGroupDesc);

				BeginDebugGroup(commandList, entity.name ? entity.name : "sprite", ColorBlack);
				SetBindGroup(commandList, 2, textureBindGroup);
				DrawIndexed(commandList, spriteIndexCount, spriteFirstIndex, spriteFirstVertex, EntityDrawId(scene, entity.id), 1);
				EndDebugGroup(commandList);
			}
		}

		{
			RENDER_BLOCK(TexQuads);

			const u32 indexCount = gfx.spriteIndices.size / sizeof(Index);
			const u32 firstIndex = gfx.spriteIndices.offset / sizeof(Index);
			const i32 firstVertex = gfx.spriteVertices.offset / sizeof(Vertex);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Shading2DQuad]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetVertexBuffer(commandList, vertexBuffer);
			SetIndexBuffer(commandList, indexBuffer);

			for (u32 i = 0; i < texQuads.batchCount; ++i)
			{
				const TexQuadBatch &batch = texQuads.batches[i];
				const BindGroupDesc textureBindGroupDesc = {
					.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Shading2DQuad], 2),
					.bindings = {
						{ .index = 0, .image = batch.image },
					},
				};
				const BindGroup textureBindGroup = GetOrCreateDynamicBindGroup(gfx, textureBindGroupDesc);

				SetBindGroup(commandList, 2, textureBindGroup);
				DrawIndexed(commandList, indexCount, firstIndex, firstVertex, batch.firstQuad, batch.quadCount);
			}
		}

		// Sky
		if (camera.projectionType == ProjectionPerspective && engine.game.runState == GameStateStopped)
		{
			RENDER_BLOCK(Sky);

			const Image &skyImage = GetTextureImage(gfx, gfx.skyTexture, gfx.grayImage);

			const BindGroupDesc bindGroupDesc = {
				.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Sky], 3),
				.bindings = {
					{ .index = 0, .sampler = gfx.skySampler },
					{ .index = 1, .image = skyImage },
				},
			};
			const BindGroup bindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Sky]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetBindGroup(commandList, 3, bindGroup);
			DrawScreenQuad(gfx, commandList);
		}

#if USE_EDITOR
		// Editor grid
		if (editor.showGrid && engine.game.runState == GameStateStopped)
		{
			RENDER_BLOCK(EditorGrid);

			const bool grid3D = camera.projectionType == ProjectionPerspective;

			SetPipeline(commandList, gfx.pipelines[grid3D ? Pipeline_Grid3D : Pipeline_Grid2D]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			DrawScreenQuad(gfx, commandList);
		}
#endif

		// Fog
		if ( engine.game.runState == GameStateRunning && engine.game.showFog )
		{
			RENDER_BLOCK(Fog);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Fog]);

			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

			DrawScreenQuad(gfx, commandList);
		}

		EndRenderPass(commandList);
	}

	// Distortion map
	{
		RENDER_BLOCK(DistortionMap);

		SetClearColorFloat4(commandList, 0, { 0.0f, 0.0f, 0.0f, 0.0f } );

		const Framebuffer distortionFramebuffer = gfx.renderTargets.distortionFramebuffer;
		BeginRenderPass(commandList, distortionFramebuffer);

		const uint2 distortionSize = GetFramebufferSize(gpu, distortionFramebuffer);
		SetViewportAndScissor(commandList, distortionSize);

		if ( gfx.distortionVertexCount > 0 )
		{
			SetPipeline(commandList, gfx.pipelines[Pipeline_DistortionMap]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetVertexBuffer(commandList, gfx.distortionVertexBuffer[frameSlot]);
			Draw(commandList, gfx.distortionVertexCount, 0);
		}

		EndRenderPass(commandList);
	}

	// Effects
	{
		RENDER_BLOCK(Effects);

		TransitionImageLayout(commandList, gfx.renderTargets.sceneImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);
		TransitionImageLayout(commandList, gfx.renderTargets.distortionImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);

		const Framebuffer effectsFramebuffer = gfx.renderTargets.effectsFramebuffer;
		BeginRenderPass(commandList, effectsFramebuffer);

		const uint2 displaySize = GetFramebufferSize(gpu, effectsFramebuffer);
		SetViewportAndScissor(commandList, displaySize);

		{ // Distortion
			RENDER_BLOCK(Distortion);

			const BindGroupLayout bindGroupLayout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Distortion], 3);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Distortion]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

			const BindGroupDesc bindGroupDesc = {
				.layout = bindGroupLayout,
				.bindings = {
					{ .index = 0, .sampler = gfx.screenSampler },
					{ .index = 1, .image = gfx.renderTargets.sceneImage },
					{ .index = 2, .image = gfx.renderTargets.distortionImage },
				},
			};
			const BindGroup textureBindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);
			SetBindGroup(commandList, 3, textureBindGroup);

			DrawScreenQuad(gfx, commandList);
		}

		{ // Particles
			RENDER_BLOCK(Particles);

			const BindGroupLayout bindGroupLayout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Particles], 3);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Particles]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetVertexBuffer(commandList, gfx.particleVertexBuffer[frameSlot]);

			for (u32 i = 0; i < gfx.particleBatchCount; ++i)
			{
				DrawTexturedBatch(gfx, commandList, bindGroupLayout, gfx.particleBatches[i]);
			}
		}

		{ // Gui
			RENDER_BLOCK(Gui);

			MemCopy(gfx.guiVertices[frameSlot], gfx.guiVerticesCPU, gfx.guiVertexCount * sizeof(GuiVertex));

			SetVertexBuffer(commandList, gfx.guiVertexBuffer[frameSlot]);

			PipelineIndex boundPipeline = Pipeline_Count;
			BindGroupLayout bindGroupLayout = {};
			for (u32 i = 0; i < gfx.guiBatchCount; ++i)
			{
				const DrawBatch &batch = gfx.guiBatches[i];
				const PipelineIndex pipelineIndex = batch.space == DrawSpace_Screen ? Pipeline_GuiScreen : Pipeline_GuiWorld;
				if ( pipelineIndex != boundPipeline )
				{
					SetPipeline(commandList, gfx.pipelines[pipelineIndex]);
					SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
					bindGroupLayout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[pipelineIndex], 3);
					boundPipeline = pipelineIndex;
				}
				DrawTexturedBatch(gfx, commandList, bindGroupLayout, batch);
			}
		}

		EndRenderPass(commandList);

		TransitionImageLayout(commandList, gfx.renderTargets.effectsImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);
	}

	// Bloom
	if ( gfx.renderTargets.hasBloom )
	{
		RENDER_BLOCK(Bloom);

		const RenderTargets &renderTargets = gfx.renderTargets;

		{ // Downsample
			RENDER_BLOCK(BloomDownsample);

			for (u32 i = 0; i < BLOOM_LEVEL_COUNT; ++i)
			{
				const PipelineIndex pipelineIndex = i == 0 ? Pipeline_BloomPrefilter : Pipeline_BloomDownsample;
				const Image sourceImage = i == 0 ? renderTargets.effectsImage : renderTargets.bloomImages[i - 1];

				DrawBloomPass(gfx, commandList, renderTargets.bloomDownsampleFramebuffers[i], pipelineIndex, sourceImage);

				TransitionImageLayout(commandList, renderTargets.bloomImages[i], ImageStateRenderTarget, ImageStateShaderInput, 0, 1);
			}
		}

		{ // Upsample
			RENDER_BLOCK(BloomUpsample);

			for (u32 i = BLOOM_LEVEL_COUNT - 1; i > 0; --i)
			{
				const Image targetImage = renderTargets.bloomImages[i - 1];

				TransitionImageLayout(commandList, targetImage, ImageStateShaderInput, ImageStateRenderTarget, 0, 1);

				DrawBloomPass(gfx, commandList, renderTargets.bloomUpsampleFramebuffers[i - 1], Pipeline_BloomUpsample, renderTargets.bloomImages[i]);

				TransitionImageLayout(commandList, targetImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);
			}
		}

		{ // Composite
			RENDER_BLOCK(BloomComposite);

			TransitionImageLayout(commandList, renderTargets.effectsImage, ImageStateShaderInput, ImageStateRenderTarget, 0, 1);

			DrawBloomPass(gfx, commandList, renderTargets.bloomCompositeFramebuffer, Pipeline_BloomComposite, renderTargets.bloomImages[0]);

			TransitionImageLayout(commandList, renderTargets.effectsImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);
		}
	}

	// Display
	{
		RENDER_BLOCK(Display);

		// Black bars where the integer-scaled scene does not cover the display
		SetClearColorFloat4(commandList, 0, { 0.0f, 0.0f, 0.0f, 1.0f } );

		const Framebuffer displayFramebuffer = GetDisplayFramebuffer(gfx);
		{
		PROFILE_GFX_BLOCK(BeginRenderPass);
		BeginRenderPass(commandList, displayFramebuffer);
		}

		const uint2 displaySize = GetFramebufferSize(gpu, displayFramebuffer);
		SetViewportAndScissor(commandList, displaySize);

		{ // Scene blit
			RENDER_BLOCK(Blit);

			const bool isPortraitRotation = preRotationDegrees == 90.0f || preRotationDegrees == 270.0f;
			const uint2 sceneSize = isPortraitRotation ? uint2{ gfx.renderTargets.sceneSize.y, gfx.renderTargets.sceneSize.x } : gfx.renderTargets.sceneSize;
			const rect viewport = GetSceneViewport(gfx.renderTargets, sceneSize, displaySize);
			const rect scissor = { viewport.pos, Min(viewport.size, displaySize) }; // In case the viewport is bigger than the display
			SetViewport(commandList, viewport);
			SetScissor(commandList, scissor);

			const BindGroupLayout bindGroupLayout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_Blit], 3);

			SetPipeline(commandList, gfx.pipelines[Pipeline_Blit]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

			const BindGroupDesc bindGroupDesc = {
				.layout = bindGroupLayout,
				.bindings = {
					{ .index = 0, .sampler = gfx.screenSampler },
					{ .index = 1, .image = gfx.renderTargets.effectsImage },
				},
			};
			const BindGroup textureBindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);
			SetBindGroup(commandList, 3, textureBindGroup);

			DrawScreenQuad(gfx, commandList, preRotationDegrees);

			SetViewportAndScissor(commandList, displaySize);
		}

#if USE_UI
		{ // Editor UI
			RENDER_BLOCK(EditorUI);

			const UI &ui = engine.ui;

			const BindGroupLayout bindGroupLayout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_UI], 3);

			SetPipeline(commandList, gfx.pipelines[Pipeline_UI]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetVertexBuffer(commandList, UI_GetVertexBuffer(ui));

			for (u32 i = 0; i < UI_DrawListCount(ui); ++i)
			{
				const UIDrawList &drawList = UI_GetDrawListAt(ui, i);
				SetScissor(commandList, drawList.scissorRect);

				const BindGroupDesc textureBindGroupDesc = {
					.layout = bindGroupLayout,
					.bindings = {
						{ .index = 0, .sampler = gfx.pointSampler },
						{ .index = 1, .image = drawList.imageHandle },
					},
				};
				const BindGroup textureBindGroup = GetOrCreateDynamicBindGroup(gfx, textureBindGroupDesc);
				SetBindGroup(commandList, 3, textureBindGroup);

				for (u32 i = 0; i < drawList.vertexRangeCount; ++i)
				{
					const UIVertexRange &range = drawList.vertexRanges[i];
					Draw(commandList, range.count, range.index);
				}
			}
		}
#endif

		EndRenderPass(commandList);
	}

#if USE_EDITOR
	EditorRender(engine, commandList);
#endif // USE_EDITOR


	TransitionImageLayout(commandList, shadowmapImage, ImageStateShaderInput, ImageStateRenderTarget, 0, 1);

	PROFILE_GPU_FRAME_END(commandList);

	EndCommandList(commandList);


	{
		PROFILE_BLOCK(Submit);
		Submit(gpu, commandList);
	}

	{
		PROFILE_BLOCK(Present);
		if ( !Present(gpu) ) {
			return false;
		}
	}

	// TODO: Check if this should be executed even if Present failed...
	PROFILE_BLOCK(EndFrame);
	EndFrame(gpu);

	return true;
}

