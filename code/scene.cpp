void SceneInitialize(Engine &engine)
{
	Scene &scene = engine.scene;

	scene.particleRandom = RandomSeed(13);

#define BIND_COMPONENT_POOL(Name, name) \
	ASSERT( OFFSET_OF(Name##Component, entityId) == 0 ); \
	scene.componentPools[ComponentType_##Name] = { \
		.items = (byte*)scene.name##Components, \
		.stride = sizeof(Name##Component), \
		.capacity = ARRAY_COUNT(scene.name##Components), \
	}

	BIND_COMPONENT_POOL(Model, model);
	BIND_COMPONENT_POOL(Sprite, sprite);
	BIND_COMPONENT_POOL(Light, light);
	BIND_COMPONENT_POOL(Particles, particles);
	BIND_COMPONENT_POOL(Collider, collider);
	BIND_COMPONENT_POOL(Script, script);
	BIND_COMPONENT_POOL(CameraRegion, cameraRegion);
	BIND_COMPONENT_POOL(Trigger, trigger);
	BIND_COMPONENT_POOL(Rope, rope);

#undef BIND_COMPONENT_POOL

	// A component reflex knows about but nothing bound above would read an empty pool
	for (u32 type = 0; type < ComponentType_Count; ++type)
	{
		const ComponentPool &pool = scene.componentPools[type];
		const ReflexStruct *reflexStruct = ComponentReflexStruct((ComponentType)type);
		ASSERT( pool.items && pool.capacity );
		ASSERT( reflexStruct && pool.stride == reflexStruct->size );
	}

	// A builtin so it survives SceneClean and keeps the same slot every run, which is
	// what lets a saved ParticlesComponent still refer to it.
	{
		const ParticleEffect desc = {
			.id = { BuiltinID_FountainParticleEffect },
			.name = InternString("fountain_fx"),
			// color and size read begin -> end over the particle's life, so this fades out
			.color = { .min = { 1.0f, 1.0f, 1.0f, 1.0f }, .max = { 1.0f, 1.0f, 1.0f, 0.0f } },
			.intensity = { .min = 1.0f, .max = 1.0f },
			.size = { .min = 1.0f, .max = 0.3f },
			.rate = 20.0f,
			.burstCount = 20,
			.duration = 0.0f, // Emits until stopped
			.loop = 1,
			// The rest are sampled per particle, between min and max
			.lifetime = { .min = 0.5f, .max = 1.5f },
			.speed = { .min = 1.0f, .max = 3.0f },
			.angle = { .min = 60.0f, .max = 120.0f }, // Degrees, a fountain pointing up
			.gravity = { 0.0f, -9.8f },
			.worldSpace = 1,
		};
		CreateParticleEffect(engine, desc);
	}

	{
		const ParticleEffect desc = {
			.id = { BuiltinID_FireParticleEffect },
			.name = InternString("fire_fx"),
			// color and size read begin -> end over the particle's life, so this fades out
			.color = { .min = { 1.0f, 0.3f, 0.0f, 0.7f }, .max = { 1.0f, 0.0f, 0.0f, 0.0f } },
			.intensity = { .min = 5.0f, .max = 10.0f },
			.size = { .min = 1.0f, .max = 2.0f },
			.rate = 50.0f,
			.burstCount = 20,
			.duration = 0.0f, // Emits until stopped
			.loop = 1,
			// The rest are sampled per particle, between min and max
			.lifetime = { .min = 0.5f, .max = 1.5f },
			.speed = { .min = 0.5f, .max = 1.0f },
			.angle = { .min = 90.0f, .max = 90.0f }, // Degrees, a fountain pointing up
			.spawnExtent = { .x = 0.2f, .y = 0.0f },
			.gravity = { 0.0f, 0.0f },
			.worldSpace = 1,
		};
		CreateParticleEffect(engine, desc);
	}
}


Sprite &GetSprite(ID id)
{
	ASSERT( Valid(id) );
	Sprite &sprite = *((Sprite*)GetObject(id));
	return sprite;
}

// Sprites keep a dense index, unlike textures: the GPU sprite data buffer and the
// parallel animation state array are both addressed by it.
u16 GetSpriteIndex(const Scene &scene, ID id)
{
	const Sprite &sprite = GetSprite(id);
	const u16 index = (u16)(&sprite - scene.sprites);
	ASSERT( index < scene.spriteCount );
	return index;
}

// Appends a sprite and gives it its ID. Null when the array is full.
static Sprite *PushSprite(Scene &scene, const Sprite &desc)
{
	if ( scene.spriteCount == MAX_SPRITES )
	{
		LOG(Warning, "Could not create sprite, the sprite array is full.\n");
		return nullptr;
	}

	const u16 index = (u16)scene.spriteCount++;
	Sprite &sprite = scene.sprites[index];
	sprite = desc;
	scene.spriteAnimStates[index] = {}; // The element held another sprite's animation before

	BindID(&sprite.id, &sprite, ReflexID_Sprite);

	return &sprite;
}

void ResolveSprite(const Graphics &gfx, Sprite &sprite)
{
	sprite.frameCount = sprite.frameCount > 0 ? sprite.frameCount : 1;

	if ( !Valid(sprite.textureId) )
	{
		LOG(Warning, "Sprite <%s> refers to texture ID %u, which does not exist.\n", sprite.name, sprite.textureId.slot);
		sprite.textureId = gfx.defaultTexture;
	}

	const Texture &tex = GetTexture(sprite.textureId);
	if ( sprite.size.x == 0 && sprite.size.y == 0 ) {
		sprite.size = tex.size;
	}
}

ID CreateSprite(Engine &engine, const Sprite &desc)
{
	Sprite *sprite = PushSprite(engine.scene, desc);
	if ( !sprite ) {
		return {};
	}

	ResolveSprite(engine.gfx, *sprite);

	return sprite->id;
}

ID FindSprite(const Scene &scene, ID textureId, uint2 pos, uint2 size)
{
	for (u32 i = 0; i < scene.spriteCount; ++i)
	{
		const Sprite &desc = scene.sprites[i];
		if (desc.textureId == textureId &&
			desc.pos.x == pos.x && desc.pos.y == pos.y &&
			desc.size.x == size.x && desc.size.y == size.y) return desc.id;
	}
	return {};
}

ID GetOrCreateSprite(Engine &engine, const Sprite &desc)
{
	ID id = FindSprite(engine.scene, desc.textureId, desc.pos, desc.size);
	if (!id)
		id = CreateSprite(engine, desc);
	return id;
}

void RemoveSprite(Scene &scene, ID id)
{
	if ( IsBuiltin(id) )
	{
		LOG(Warning, "Ignoring an attempt to remove builtin sprite <%s>.\n", GetSprite(id).name);
		return;
	}

	if (id)
	{
		// Marks only. The sprite keeps its element until CompactSprites, so the tiles
		// and entities still drawing it this frame have something valid to read.
		GetSprite(id).id = {};
		Invalidate(id);
	}
}

static COMPACT_MOVE(MoveSprite)
{
	Scene &scene = *(Scene*)data;
	scene.spriteAnimStates[dstIndex] = scene.spriteAnimStates[srcIndex];
}

void CompactSprites(Scene &scene)
{
	COMPACT_ARRAY_BY_ID(Sprite, scene.sprites, scene.spriteCount, id,
			MoveSprite, nullptr, &scene);
}

void AnimateSprites(Scene &scene, f32 deltaSeconds)
{
	PROFILE_BLOCK(AnimateSprites);

	for (u32 i = 0; i < scene.spriteCount; ++i)
	{
		const Sprite &sprite = scene.sprites[i];
		if (sprite.frameCount <= 1) continue;
		SpriteAnimState &state = scene.spriteAnimStates[i];
		state.elapsedTime += deltaSeconds;
		const f32 totalDuration = (f32)sprite.frameCount / (f32)sprite.fps;
		if (sprite.loop && state.elapsedTime >= totalDuration)
			state.elapsedTime = fmodf(state.elapsedTime, totalDuration);
		state.currentFrame = (u32)(state.elapsedTime * (f32)sprite.fps);
		if (state.currentFrame >= sprite.frameCount)
			state.currentFrame = sprite.frameCount - 1;
	}

	const ComponentPool &pool = scene.componentPools[ComponentType_Sprite];
	for (u32 i = 0; i < pool.count; ++i)
	{
		SpriteComponent &component = scene.spriteComponents[i];
		if (component.animSpriteId != component.spriteId) {
			component.animSpriteId = component.spriteId;
			component.animSeconds = 0.0f;
		} else if (!component.animPaused) {
			component.animSeconds += deltaSeconds;
		}

		component.animFrame = 0;
		if (!Valid(component.spriteId)) continue;
		const Sprite &sprite = GetSprite(component.spriteId);
		if (sprite.frameCount <= 1 || sprite.fps == 0) continue;
		const f32 totalDuration = (f32)sprite.frameCount / (f32)sprite.fps;
		if (sprite.loop && component.animSeconds >= totalDuration)
			component.animSeconds = fmodf(component.animSeconds, totalDuration);
		component.animFrame = Min((u32)(component.animSeconds * (f32)sprite.fps), sprite.frameCount - 1);
	}
}


////////////////////////////////////////////////////////////////////////
// Particle effect management

ParticleEffect &GetParticleEffect(ID id)
{
	ASSERT( Valid(id) );
	ParticleEffect &effect = *((ParticleEffect*)GetObject(id));
	return effect;
}

static ParticleEffect *PushParticleEffect(Scene &scene, const ParticleEffect &desc)
{
	if ( scene.particleEffectCount == MAX_PARTICLE_EFFECTS )
	{
		LOG(Warning, "Could not create particle effect, the particle effect array is full.\n");
		return nullptr;
	}

	ParticleEffect &effect = scene.particleEffects[scene.particleEffectCount++];
	effect = desc;

	BindID(&effect.id, &effect, ReflexID_ParticleEffect);

	return &effect;
}

void ResolveParticleEffect(ParticleEffect &effect)
{
	effect.name = InternString(effect.name);

	// An effect with no sprite is a valid work in progress, but one naming a sprite that
	// is not there would silently draw nothing, so it is worth a word.
	if ( effect.spriteID.slot != 0 && !Valid(effect.spriteID) )
	{
		LOG(Warning, "Particle effect <%s> refers to sprite ID %u, which does not exist.\n", effect.name, effect.spriteID.slot);
		effect.spriteID = {};
	}

	const f32 life = effect.lifetime.max;
	effect.reach = Length(effect.spawnOffset) + Length(effect.spawnExtent)
		+ Max(Abs(effect.speed.min), Abs(effect.speed.max)) * life
		+ 0.5f * Length(effect.gravity) * life * life
		+ Max(effect.size.min, effect.size.max) / ART_PIXELS_PER_METER;
}

ID CreateParticleEffect(Engine &engine, const ParticleEffect &desc)
{
	ParticleEffect *effect = PushParticleEffect(engine.scene, desc);
	if ( !effect ) {
		return {};
	}

	ResolveParticleEffect(*effect);

	return effect->id;
}

void RemoveParticleEffect(Scene &scene, ID id)
{
	if ( IsBuiltin(id) )
	{
		LOG(Warning, "Ignoring an attempt to remove builtin particle effect <%s>.\n", GetParticleEffect(id).name);
		return;
	}

	if (id)
	{
		GetParticleEffect(id).id = {};
		Invalidate(id);
	}
}

void CompactParticleEffects(Scene &scene)
{
	COMPACT_ARRAY_BY_ID(ParticleEffect, scene.particleEffects, scene.particleEffectCount, id, nullptr, nullptr, nullptr);
}



////////////////////////////////////////////////////////////////////////
// Particle simulation

static void SpawnParticle(Scene &scene, ID entityId, const ParticleEffect &effect)
{
	// Dropping the newest is cheaper than hunting for the oldest, and at the cap
	// nobody can tell the difference
	if ( scene.particleCount == MAX_PARTICLES ) { return; }

	const Entity &entity = GetEntity(entityId);

	const float3 jitter = {
		effect.spawnExtent.x * RandomBipolar(scene.particleRandom),
		effect.spawnExtent.y * RandomBipolar(scene.particleRandom),
		effect.spawnExtent.z * RandomBipolar(scene.particleRandom),
	};
	const f32 angle = RandomRange(scene.particleRandom, effect.angle) * ToRadians;
	const f32 speed = RandomRange(scene.particleRandom, effect.speed);
	const float3 origin = effect.worldSpace ? entity.position : float3{};

	Particle &p = scene.particles[scene.particleCount++];
	p = {
		.pos = origin + effect.spawnOffset + jitter,
		.vel = { Cos(angle) * speed, Sin(angle) * speed },
		.age = 0.0f,
		.lifetime = Max(RandomRange(scene.particleRandom, effect.lifetime), 0.0001f), // Divided by at draw time
		.effectId = effect.id,
		// Only local-space particles need to know their emitter
		.entityId = effect.worldSpace ? ID{} : entityId,
	};
}

static void StepParticle(Particle &p, const ParticleEffect &effect, f32 deltaSeconds)
{
	p.vel += deltaSeconds * effect.gravity;
	p.vel = effect.dragFactor * p.vel;
	p.pos += deltaSeconds * p.vel;
}

static bool EmitterReachesView(const Graphics &gfx, const Entity &entity, const ParticleEffect &effect)
{
	constexpr f32 CAMERA_MARGIN = 2.0f;

	const float4 view = GetCameraViewRect(gfx.camera, GetSceneAspectRatio(gfx), entity.position.z);
	const f32 reach = effect.reach + CAMERA_MARGIN;
	const float2 extent = { reach, reach };
	return Intersects(entity.position.xy - extent, entity.position.xy + extent, view.xy, view.zw);
}

static bool EmitsContinuously(const ParticleEffect &effect)
{
	return effect.loop || effect.duration <= 0.0f;
}

static void PrewarmParticles(Scene &scene, ID entityId, ParticleEffect &effect, f32 seconds)
{
	const u32 count = (u32)(effect.rate * seconds);
	effect.dragFactor = Exp(-effect.drag * SIMULATE_SECONDS);
	for (u32 i = 1; i <= count && scene.particleCount < MAX_PARTICLES; ++i)
	{
		SpawnParticle(scene, entityId, effect);
		Particle &p = scene.particles[scene.particleCount - 1];

		const f32 age = (f32)i / effect.rate;
		if ( age >= p.lifetime ) {
			--scene.particleCount;
			continue;
		}

		// Stepped rather than solved, because drag is integrated per step
		// and a closed form would not land where the simulation does
		while ( p.age < age )
		{
			StepParticle(p, effect, SIMULATE_SECONDS);
			p.age += SIMULATE_SECONDS;
		}
	}
}

void UpdateParticles(Scene &scene, f32 deltaSeconds)
{
	Engine &engine = GetEngine();

	// Only the game camera fits GetCameraViewRect: the editor's can look anywhere
	const bool cullEmitters = engine.game.runState == GameStateRunning;

	// Emission
	const u32 particleComponentCount = scene.componentPools[ComponentType_Particles].count;
	for (u32 i = 0; i < particleComponentCount; ++i)
	{
		ParticlesComponent &particles = scene.particlesComponents[i];
		if ( !particles.playing || !particles.effectId ) { continue; }

		ParticleEffect &effect = GetParticleEffect(particles.effectId);

		particles.elapsedTime += deltaSeconds;
		if ( effect.duration > 0.0f && particles.elapsedTime >= effect.duration )
		{
			if ( effect.loop ) {
				particles.elapsedTime -= effect.duration;
			} else {
				particles.playing = 0; // Already-live particles still finish their lives
				continue;
			}
		}

		// After the timers so a one-shot still ends on time, and before the accumulator
		// so coming back into view does not release everything owed as one burst
		const Entity &emitter = GetEntity(particles.entityId);
		if ( cullEmitters && (emitter.activity != Activity_Active || !EmitterReachesView(engine.gfx, emitter, effect)) )
		{
			particles.culledSeconds += deltaSeconds;
			continue;
		}

		if ( particles.culledSeconds > 0.0f )
		{
			// Only the time spent culled, or owed by PlayParticles' prewarm: what was emitted
			// before that is still alive, and replaying it would double the density at the edge of the view
			if ( EmitsContinuously(effect) ) {
				PrewarmParticles(scene, particles.entityId, effect, Min(particles.culledSeconds, effect.lifetime.max));
			}
			particles.culledSeconds = 0.0f;
		}

		// The accumulator is what keeps a rate of 3.5/s from rounding to 3 or 4
		particles.emitAccum += effect.rate * deltaSeconds;
		while ( particles.emitAccum >= 1.0f )
		{
			SpawnParticle(scene, particles.entityId, effect);
			particles.emitAccum -= 1.0f;
		}
	}

	for (u32 e = 0; e < scene.particleEffectCount; ++e)
	{
		ParticleEffect &effect = scene.particleEffects[e];
		effect.dragFactor = Exp(-effect.drag * deltaSeconds);
	}

	// Integration. Swap-remove keeps the array packed, so the draw pass is a flat walk.
	for (u32 i = 0; i < scene.particleCount; )
	{
		Particle &p = scene.particles[i];
		p.age += deltaSeconds;

		// A dead effect takes its particles with it, and so does a dead emitter for the
		// local-space ones: a slot that was set but no longer resolves
		const bool orphaned = ( p.entityId.slot != 0 && !Valid(p.entityId) );
		if ( p.age >= p.lifetime || !p.effectId || orphaned )
		{
			scene.particles[i] = scene.particles[--scene.particleCount];
			continue;
		}

		const ParticleEffect &effect = GetParticleEffect(p.effectId);
		StepParticle(p, effect, deltaSeconds);
		++i;
	}
}

void PlayParticles(Scene &scene, ID entityId)
{
	if ( entityId )
	{
		const Entity &entity = GetEntity(entityId);
		if ( HasComponents(scene, entity.id, Component_Particles) )
		{
			ParticlesComponent &particles = GetParticles(scene, entity.id);
			if ( particles.effectId )
			{
				particles.playing = 1;
				particles.elapsedTime = 0.0f;
				particles.emitAccum = 0.0f;
				particles.culledSeconds = 0.0f;

				ParticleEffect &effect = GetParticleEffect(particles.effectId);

				if ( particles.prewarm && EmitsContinuously(effect) && effect.rate > 0.0f )
				{
					// Past the longest lifetime everything emitted earlier is dead, so this
					// window is the whole steady state. The burst would be dead too.
					// Owed rather than spawned: UpdateParticles pays it once the emitter is
					// Active and in view, so emitters outside the current room cost nothing.
					particles.culledSeconds = effect.lifetime.max;
				}
				else
				{
					for (u32 i = 0; i < effect.burstCount; ++i)
					{
						SpawnParticle(scene, entityId, effect);
					}
				}
			}
		}
	}
}

void StopParticles(Scene &scene, ID entityId)
{
	if ( entityId )
	{
		const Entity &entity = GetEntity(entityId);
		if ( HasComponents(scene, entity.id, Component_Particles) )
		{
			ParticlesComponent &particles = GetParticles(scene, entity.id);
			particles.playing = 0;
		}
	}
}

void StartParticles(Scene &scene)
{
	const u32 particleComponentCount = scene.componentPools[ComponentType_Particles].count;
    for (u32 i = 0; i < particleComponentCount; ++i)
    {
        if ( scene.particlesComponents[i].playOnStart ) {
            PlayParticles(scene, scene.particlesComponents[i].entityId);
        }
    }
}

void ClearParticles(Scene &scene)
{
	scene.particleCount = 0;

	const u32 particleComponentCount = scene.componentPools[ComponentType_Particles].count;
	for (u32 i = 0; i < particleComponentCount; ++i)
	{
		ParticlesComponent &particles = scene.particlesComponents[i];
		particles.playing = 0;
		particles.emitAccum = 0.0f;
		particles.elapsedTime = 0.0f;
		particles.culledSeconds = 0.0f;
	}
}

static f32 RopeSegmentLength(const RopeComponent &rope)
{
	if ( rope.spriteId && !rope.spritePerSegment && rope.nodeCount > 1 ) {
		const Sprite &sprite = GetSprite(rope.spriteId);
		return (f32)sprite.size.y / ART_PIXELS_PER_METER / (rope.nodeCount - 1);
	}
	return rope.segmentLength;
}

static f32 RopeNodePosition(const RopeComponent &rope, f32 distance)
{
	const f32 segmentLength = RopeSegmentLength(rope);
	if ( rope.nodeCount < 2 || segmentLength <= 0.0f ) {
		return 0.0f;
	}
	return Clamp(distance / segmentLength, 0.0f, (f32)(rope.nodeCount - 1));
}

static float2 RopePointAt(const RopeComponent &rope, const float2 *points, f32 distance)
{
	if ( rope.nodeCount < 2 ) {
		return points[0];
	}
	const f32 position = RopeNodePosition(rope, distance);
	const u32 k = Min((u32)position, rope.nodeCount - 2);
	return Lerp(points[k], points[k + 1], position - k);
}

void ResetRopes(Scene &scene)
{
	const u32 ropeCount = scene.componentPools[ComponentType_Rope].count;
	for (u32 i = 0; i < ropeCount; ++i)
	{
		RopeComponent &rope = scene.ropeComponents[i];
		const float2 anchor = GetEntity(rope.entityId).position.xy;

		rope.nodeCount = Min(rope.segmentCount, MAX_ROPE_SEGMENTS) + 1;
		const f32 segmentLength = RopeSegmentLength(rope);
		for (u32 k = 0; k < rope.nodeCount; ++k)
		{
			rope.nodes[k] = anchor - float2{ 0.0f, k * segmentLength };
			rope.prevNodes[k] = rope.nodes[k];
			rope.invMasses[k] = ( k == 0 ) ? 0.0f : 1.0f;
		}

		rope.gripped = false;
		rope.gripAcceleration = {};
	}
}

void SimulateRopes(Scene &scene, f32 deltaSeconds)
{
	constexpr f32 kDampingAt60Hz = 0.99f;
	constexpr float2 gravity = float2{0.0f, -9.8f};
	constexpr u32 kIterations = 5;
	const f32 dt2 = deltaSeconds * deltaSeconds;
	const f32 damping = Pow(kDampingAt60Hz, deltaSeconds * 60.0f);

	const u32 ropeCount = scene.componentPools[ComponentType_Rope].count;
	for (u32 i = 0; i < ropeCount; ++i)
	{
		RopeComponent &rope = scene.ropeComponents[i];
		const bool gripped = rope.gripped;
		const float2 gripAcceleration = rope.gripAcceleration;
		rope.gripped = false;
		rope.gripAcceleration = {};

		const Entity &entity = GetEntity(rope.entityId);
		if ( entity.activity != Activity_Active ) { continue; }

		const f32 segmentLength = RopeSegmentLength(rope);

		f32 w[MAX_ROPE_NODES];
		for (u32 n = 0; n < rope.nodeCount; ++n)
		{
			w[n] = rope.invMasses[n];
		}

		u32 gripNode = U32_MAX;
		if ( gripped )
		{
			gripNode = (u32)Round(RopeNodePosition(rope, rope.gripDistance));
			if ( w[gripNode] > 0.0f ) {
				w[gripNode] = rope.gripInvMass;
			}
		}

		rope.prevNodes[0] = entity.prevPosition.xy;
		rope.nodes[0] = entity.position.xy;

		// Motion pass
		for (u32 n = 1; n < rope.nodeCount; ++n)
		{
			if ( w[n] == 0.0f ) { continue; }
			const float2 accel = ( n == gripNode ) ? gravity + gripAcceleration : gravity;
			const float2 x = rope.nodes[n] + damping * (rope.nodes[n] - rope.prevNodes[n]) + accel * dt2;
			rope.prevNodes[n] = rope.nodes[n];
			rope.nodes[n] = x;
		}

		// Constraint pass
		for (u32 iteration = 0; iteration < kIterations; ++iteration)
		{
			for (u32 s = 0; s + 1 < rope.nodeCount; ++s) // segments
			{
				const float2 delta = rope.nodes[s+1] - rope.nodes[s];
				const f32 d = Length(delta);
				const f32 w1 = w[s];
				const f32 w2 = w[s+1];
				if ( d > 0.0f && w1 + w2 > 0.0f )
				{
					const f32 err = d - segmentLength;
					const f32 scale = err / (d * (w1 + w2));
					rope.nodes[s] += (w1 * scale) * delta;
					rope.nodes[s+1] -= (w2 * scale) * delta;
				}
			}
		}

		// Inextensibility pass
		for (u32 n = 1; n < rope.nodeCount; ++n) // segments
		{
			if ( w[n] == 0.0f ) { continue; }
			const float2 delta = rope.nodes[n] - rope.nodes[n-1];
			const f32 d = Length(delta);
			if ( d > 0.0f )
			{
				const f32 err = d - segmentLength;
				const float2 correction = (err / d) * delta;
				rope.nodes[n] -= correction;
			}
		}
	}
}



////////////////////////////////////////////////////////////////////////
// Room management

Room &GetRoom(ID id)
{
	if ( !Valid(id) )
	{
		static u32 warnedSlot = U32_MAX;
		if ( warnedSlot != id.slot ) {
			warnedSlot = id.slot;
			LOG(Warning, "GetRoom: room ID %u does not exist, a stub room is returned instead.\n", id.slot);
		}

		// Handed out writable, so it is cleared of whatever the last caller left in it
		static Room stub;
		stub = {};
		return stub;
	}

	Room &room = *((Room*)GetObject(id));
	return room;
}

u16 GetRoomIndex(const Scene &scene, ID id)
{
	const Room &room = GetRoom(id);
	const u16 index = (u16)(&room - scene.rooms);
	ASSERT( index < scene.roomCount );
	return index;
}

static COMPACT_MOVE(MoveRoom)
{
	Scene &scene = *(Scene*)data;
	Room &room = scene.rooms[dstIndex];

	for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		if (room.layers[i].initialized) {
			SetObject(room.layers[i].id, &room.layers[i]);
		}
	}
}

void CompactRooms(Scene &scene)
{
	COMPACT_ARRAY_BY_ID(Room, scene.rooms, scene.roomCount, id, MoveRoom, nullptr, &scene);
}


////////////////////////////////////////////////////////////////////////
// Entity management

Entity &GetEntity(ID id)
{
	if ( !Valid(id) )
	{
		static u32 warnedSlot = U32_MAX;
		if ( warnedSlot != id.slot ) {
			warnedSlot = id.slot;
			LOG(Warning, "GetEntity: entity ID %u does not exist, a stub entity is returned instead.\n", id.slot);
		}

		// Handed out writable, so it is cleared of whatever the last caller left in it
		static Entity stub;
		stub = {};
		return stub;
	}

	Entity &entity = *((Entity*)GetObject(id));
	return entity;
}

// Entities keep a dense index, unlike textures: the GPU entity buffer is addressed by it.
u16 GetEntityIndex(const Scene &scene, ID entityId)
{
	const Entity &entity = GetEntity(entityId);
	const u16 index = (u16)(&entity - scene.entities);
	ASSERT( index < scene.entityCount );
	return index;
}

bool HasComponents(const Scene &scene, ID entityId, ComponentFlags components)
{
	if ( !Valid(entityId) ) {
		return false;
	}
	const u16 index = GetEntityIndex(scene, entityId);
	for (u32 type = 0; type < ComponentType_Count; ++type)
	{
		const bool wanted = ( components & (1 << type) ) != 0;
		if ( wanted && scene.entityComponentIndex[index][type] == NO_COMPONENT ) {
			return false;
		}
	}
	return true;
}

static void *ComponentAt(const ComponentPool &pool, u32 index)
{
	void *component = pool.items + index * pool.stride;
	return component;
}

void *AddComponentSlot(Scene &scene, ID entityId, ComponentType componentType)
{
	ComponentPool &pool = scene.componentPools[componentType];
	const u16 entityIndex = GetEntityIndex(scene, entityId);

	u16 slot = scene.entityComponentIndex[entityIndex][componentType];
	if ( slot == NO_COMPONENT )
	{
		if (pool.count == pool.capacity) {
			LOG(Warning, "Could not add a <%s> component, its pool is full.\n", ComponentNames[componentType]);
			return nullptr;
		}

		slot = (u16)pool.count++;
		scene.entityComponentIndex[entityIndex][componentType] = slot;
	}

	void *component = ComponentAt(pool, slot);
	MemSet(component, pool.stride, 0);
	*(ID*)component = entityId;
	return component;
}

void RemoveComponentSlot(Scene &scene, ID entityId, ComponentType componentType)
{
	ComponentPool &pool = scene.componentPools[componentType];
	const u16 entityIndex = GetEntityIndex(scene, entityId);

	const u16 slot = scene.entityComponentIndex[entityIndex][componentType];
	if (slot == NO_COMPONENT) {
		return;
	}

	const u16 last = (u16)(--pool.count);
	if (slot != last)
	{
		void *moved = ComponentAt(pool, slot);
		MemCopy(moved, ComponentAt(pool, last), pool.stride);
		const ID movedEntityId = *(const ID*)moved;
		scene.entityComponentIndex[ GetEntityIndex(scene, movedEntityId) ][componentType] = slot;
	}

	scene.entityComponentIndex[entityIndex][componentType] = NO_COMPONENT;
}

void *GetComponentSlot(const Scene &scene, ID entityId, ComponentType componentType)
{
	const u16 slot = scene.entityComponentIndex[GetEntityIndex(scene, entityId)][componentType];
	ASSERT( slot != NO_COMPONENT );
	void *component = ComponentAt(scene.componentPools[componentType], slot);
	return component;
}

static void UpdateModelGeometry(Graphics &gfx, ModelComponent &model)
{
	model.vertices = GetVerticesForGeometryType(gfx, model.geometryType);
	model.indices = GetIndicesForGeometryType(gfx, model.geometryType);
}

static ModelComponent *AddModel(Engine &engine, ID entityId)
{
	ModelComponent *model = (ModelComponent*)AddComponentSlot(engine.scene, entityId, ComponentType_Model);
	if ( model )
	{
		model->materialId = engine.gfx.defaultMaterial;
		model->geometryType = GeometryTypeCube;
		UpdateModelGeometry(engine.gfx, *model);
	}
	return model;
}

ModelComponent &GetModel(Scene &scene, ID entityId)
{
	ModelComponent &model = *(ModelComponent*)GetComponentSlot(scene, entityId, ComponentType_Model);
	return model;
}

const ModelComponent &GetModel(const Scene &scene, ID entityId)
{
	const ModelComponent &model = *(const ModelComponent*)GetComponentSlot(scene, entityId, ComponentType_Model);
	return model;
}

void SetModelGeometryType(Engine &engine, ModelComponent &model, GeometryType geometryType)
{
	model.geometryType = geometryType;
	UpdateModelGeometry(engine.gfx, model);
}

ScriptComponent *AddScript(Scene &scene, ID entityId)
{
	if ( !Valid(entityId) ) {
		LOG(Warning, "AddScript: entity ID %u does not exist.\n", entityId.slot);
		return nullptr;
	}

	if ( HasComponents(scene, entityId, Component_Script) ) {
		LOG(Warning, "AddScript: the entity already has a script component.\n");
		return nullptr;
	}

	ScriptComponent *component = (ScriptComponent*)AddComponentSlot(scene, entityId, ComponentType_Script);
	return component;
}

static SpriteComponent *AddSpriteComponent(Scene &scene, ID entityId)
{
	SpriteComponent *sprite = (SpriteComponent*)AddComponentSlot(scene, entityId, ComponentType_Sprite);
	return sprite;
}

SpriteComponent &GetSprite(Scene &scene, ID entityId)
{
	SpriteComponent &sprite = *(SpriteComponent*)GetComponentSlot(scene, entityId, ComponentType_Sprite);
	return sprite;
}

const SpriteComponent &GetSprite(const Scene &scene, ID entityId)
{
	const SpriteComponent &sprite = *(const SpriteComponent*)GetComponentSlot(scene, entityId, ComponentType_Sprite);
	return sprite;
}

// Most callers only want the ID and do not care whether the entity has the component,
// so these answer with a null ID instead of making every site test for it first
ID EntityMaterialId(const Scene &scene, ID entityId)
{
	if ( !HasComponents(scene, entityId, Component_Model) ) {
		return {};
	}
	return GetModel(scene, entityId).materialId;
}

ID EntitySpriteId(const Scene &scene, ID entityId)
{
	if ( !HasComponents(scene, entityId, Component_Sprite) ) {
		return {};
	}
	return GetSprite(scene, entityId).spriteId;
}

static LightComponent *AddLight(Scene &scene, ID entityId)
{
	LightComponent *light = (LightComponent*)AddComponentSlot(scene, entityId, ComponentType_Light);
	if ( light )
	{
		light->type = LightType_Point;
		light->color = Float3(1.0f);
		light->intensity = 2.0f;
		light->radius = 5.0f;
	}
	return light;
}

LightComponent &GetLight(Scene &scene, ID entityId)
{
	LightComponent &light = *(LightComponent*)GetComponentSlot(scene, entityId, ComponentType_Light);
	return light;
}

const LightComponent &GetLight(const Scene &scene, ID entityId)
{
	const LightComponent &light = *(const LightComponent*)GetComponentSlot(scene, entityId, ComponentType_Light);
	return light;
}

static ParticlesComponent *AddParticles(Scene &scene, ID entityId)
{
	ParticlesComponent *particles = (ParticlesComponent*)AddComponentSlot(scene, entityId, ComponentType_Particles);
	if ( particles )
	{
		particles->effectId = { BuiltinID_FountainParticleEffect };
		particles->playOnStart = 1;
	}
	return particles;
}

ParticlesComponent &GetParticles(Scene &scene, ID entityId)
{
	ParticlesComponent &particles = *(ParticlesComponent*)GetComponentSlot(scene, entityId, ComponentType_Particles);
	return particles;
}

const ParticlesComponent &GetParticles(const Scene &scene, ID entityId)
{
	const ParticlesComponent &particles = *(const ParticlesComponent*)GetComponentSlot(scene, entityId, ComponentType_Particles);
	return particles;
}

static ColliderComponent *AddCollider(Scene &scene, ID entityId)
{
	ColliderComponent *collider = (ColliderComponent*)AddComponentSlot(scene, entityId, ComponentType_Collider);
	if ( collider )
	{
		collider->size = float2{1.0f, 1.0f};
	}
	return collider;
}

ColliderComponent &GetCollider(Scene &scene, ID entityId)
{
	ColliderComponent &collider = *(ColliderComponent*)GetComponentSlot(scene, entityId, ComponentType_Collider);
	return collider;
}

const ColliderComponent &GetCollider(const Scene &scene, ID entityId)
{
	const ColliderComponent &collider = *(const ColliderComponent*)GetComponentSlot(scene, entityId, ComponentType_Collider);
	return collider;
}

static CameraRegionComponent *AddCameraRegion(Scene &scene, ID entityId)
{
	CameraRegionComponent *region = (CameraRegionComponent*)AddComponentSlot(scene, entityId, ComponentType_CameraRegion);
	if ( region )
	{
		region->size = float2{20.0f, 12.0f};
	}
	return region;
}

static TriggerComponent *AddTrigger(Scene &scene, ID entityId)
{
	TriggerComponent *trigger = (TriggerComponent*)AddComponentSlot(scene, entityId, ComponentType_Trigger);
	return trigger;
}

static RopeComponent *AddRope(Scene &scene, ID entityId)
{
	RopeComponent *rope = (RopeComponent*)AddComponentSlot(scene, entityId, ComponentType_Rope);
	if ( rope )
	{
		rope->segmentCount = 8;
		rope->segmentLength = 0.5f;
		rope->spritePerSegment = 1;
	}
	return rope;
}

ScriptComponent &GetScript(Scene &scene, ID entityId)
{
	ScriptComponent &script = *(ScriptComponent*)GetComponentSlot(scene, entityId, ComponentType_Script);
	return script;
}

const ScriptComponent &GetScript(const Scene &scene, ID entityId)
{
	const ScriptComponent &script = *(const ScriptComponent*)GetComponentSlot(scene, entityId, ComponentType_Script);
	return script;
}

TriggerComponent &GetTrigger(Engine &engine, ID entityId)
{
	TriggerComponent &trigger = *(TriggerComponent*)GetComponentSlot(engine.scene, entityId, ComponentType_Trigger);
	return trigger;
}

const TriggerComponent &GetTrigger(const Engine &engine, ID entityId)
{
	const TriggerComponent &trigger = *(const TriggerComponent*)GetComponentSlot(engine.scene, entityId, ComponentType_Trigger);
	return trigger;
}

// The high half indexes the GPU entity buffer, the low half is the entity's ID slot.
// The shaders pull the index back out with a >>16 and compare the whole value against
// globals.selectedEntity, so both halves have to stay where they are.
CT_ASSERT(ILU_ID_MAX_SLOTS <= U16_MAX);

u32 EntityDrawId(const Scene &scene, ID entityId)
{
	const u32 index = GetEntityIndex(scene, entityId);
	const u32 drawId = (index << 16) | entityId.slot;
	return drawId;
}

ID EntityFromDrawId(u32 drawId)
{
	// The readback is a frame behind, but slots are never recycled, so a stale one
	// either still names the same entity or has gone invalid for good. Slot 0 is the
	// background, and never resolves.
	const ID entityId = { .slot = drawId & 0xFFFF };
	return Valid(entityId) ? entityId : ID{};
}

static COMPACT_MOVE(MoveEntity)
{
	Scene &scene = *(Scene*)data;
	for (u32 type = 0; type < ComponentType_Count; ++type) {
		scene.entityComponentIndex[dstIndex][type] = scene.entityComponentIndex[srcIndex][type];
	}
}

static COMPACT_REMOVE(ClearEntityComponents)
{
	Scene &scene = *(Scene*)data;
	for (u32 type = 0; type < ComponentType_Count; ++type) {
		scene.entityComponentIndex[index][type] = NO_COMPONENT;
	}
}

void CompactEntities(Scene &scene)
{
	COMPACT_ARRAY_BY_ID(Entity, scene.entities, scene.entityCount, id, MoveEntity, ClearEntityComponents, &scene);
}

void EntitySetPosition(Entity &entity, float3 position)
{
	entity.position = position;
	entity.prevPosition = position;
}

void EntityTeleport(Entity &entity, float3 position)
{
	EntitySetPosition(entity, position);
	GetEngine().game.teleportedEntity = entity.id;
}

ComponentDesc *PushComponentDesc(ComponentDescArray &components, ComponentType type)
{
	ComponentDesc *desc = PushArrayElement(components);
	if ( !desc ) {
		LOG(Warning, "Could not push a <%s> component descriptor, the array is full.\n", ComponentNames[type]);
		return nullptr;
	}

	desc->type = type;
	return desc;
}

ComponentDescArray GatherEntityComponentDescs(Engine &engine, ID entityId, ComponentDescPool &componentPool, PropertyDescPool &propertyPool)
{
	Scene &scene = engine.scene;

	ComponentDescArray components = AllocEmptyArray(componentPool, ComponentType_Count);

	for (u32 type = 0; type < ComponentType_Count; ++type)
	{
		const ComponentFlags bit = 1 << type;

		if ( HasComponents(scene, entityId, bit) ) {

			if ( type == ComponentType_Script )
			{
				const ScriptComponent &scriptComponent = GetScript(scene, entityId);
				if ( scriptComponent.name )
				{
					if ( ComponentDesc *desc = PushComponentDesc(components, ComponentType_Script) ) {
						desc->scriptName = scriptComponent.name;
						if ( scriptComponent.structIndex != NULL_SCRIPT )
						{
							const Script &script = GetScriptAt(scriptComponent.structIndex);
							desc->properties = MakePropertyDescArray(*script.reflexStruct, scriptComponent.data, propertyPool);
						}
					}
				}
			}
			else if ( ComponentDesc *desc = PushComponentDesc(components, (ComponentType)type) )
			{
				void *componentData = GetComponentSlot(scene, entityId, (ComponentType)type);
				const ReflexStruct *reflexStruct = ComponentReflexStruct((ComponentType)type);
				desc->properties = MakePropertyDescArray(*reflexStruct, componentData, propertyPool);
			}
		}
	}

	return components;
}

void AddComponent(Engine &engine, ID entityId, ComponentType type)
{
	if ( !Valid(entityId) ) {
		LOG(Warning, "AddComponent: entity ID %u does not exist.\n", entityId.slot);
		return;
	}

	switch ( type )
	{
		case ComponentType_CameraRegion:
			AddCameraRegion(engine.scene, entityId);
			break;

		case ComponentType_Collider:
			AddCollider(engine.scene, entityId);
			break;

		case ComponentType_Light:
			AddLight(engine.scene, entityId);
			break;

		case ComponentType_Model:
			AddModel(engine, entityId);
			break;

		case ComponentType_Particles:
			AddParticles(engine.scene, entityId);
			break;

		case ComponentType_Rope:
			AddRope(engine.scene, entityId);
			break;

		case ComponentType_Script:
			AddScript(engine.scene, entityId);
			break;

		case ComponentType_Sprite:
			AddSpriteComponent(engine.scene, entityId);
			break;

		case ComponentType_Trigger:
			AddTrigger(engine.scene, entityId);
			break;

		default:
			LOG(Warning, "Ignoring an attempt to add a component of unknown type %u.\n", type);
			break;
	}
}

void RemoveComponent(Engine &engine, ID entityId, ComponentType componentType)
{
	if ( !entityId ) {
		LOG(Warning, "Ignoring an attempt to remove a component from an invalid entity\n");
		return;
	}

	if ( componentType >= ComponentType_Count ) {
		LOG(Warning, "Ignoring an attempt to remove a component of unknown type: %u\n", componentType);
		return;
	}

	if ( componentType == ComponentType_Script ) {
		RemoveScript(engine, entityId);
	} else {
		RemoveComponentSlot(engine.scene, entityId, componentType);
	}
}

void AddComponent(Engine &engine, ID entityId, const ComponentDesc &desc)
{
	if ( !Valid(entityId) ) {
		LOG(Warning, "AddComponent: entity ID %u does not exist.\n", entityId.slot);
		return;
	}

	if ( desc.type >= ComponentType_Count ) {
		LOG(Warning, "Ignoring a component descriptor of unknown type %u.\n", desc.type);
		return;
	}

	AddComponent(engine, entityId, desc.type);

	// Its pool was full, and AddComponent already said so
	if ( !HasComponents(engine.scene, entityId, (ComponentFlags)(1 << desc.type)) ) {
		return;
	}

	const ReflexStruct *reflexStruct = ComponentReflexStruct(desc.type);
	void *component = GetComponentSlot(engine.scene, entityId, desc.type);

	if ( desc.type != ComponentType_Script ) {
		ApplyPropertyDescArray(*reflexStruct, component, desc.properties);
	}

	// What the components keep beyond their properties. The IDs saved in a scene are only
	// checked here, where the entity can still be named in the warning.
	switch ( desc.type )
	{
		case ComponentType_Model:
		{
			ModelComponent &model = *(ModelComponent*)component;

			if ( model.materialId.slot != 0 && !Valid(model.materialId) )
			{
				LOG(Warning, "Entity <%s> refers to material ID %u, which does not exist.\n", GetEntity(entityId).name, model.materialId.slot);
				model.materialId = engine.gfx.defaultMaterial;
			}

			UpdateModelGeometry(engine.gfx, model);
			break;
		}

		case ComponentType_Sprite:
		{
			SpriteComponent &sprite = *(SpriteComponent*)component;

			if ( sprite.spriteId.slot != 0 && !Valid(sprite.spriteId) )
			{
				LOG(Warning, "Entity <%s> refers to sprite ID %u, which does not exist.\n", GetEntity(entityId).name, sprite.spriteId.slot);
				sprite.spriteId = {};
			}
			break;
		}

		case ComponentType_Script:
		{
			ScriptComponent &scriptComponent = *(ScriptComponent*)component;
			SetScript(engine, scriptComponent, desc.scriptName);
			if ( scriptComponent.structIndex != NULL_SCRIPT )
			{
				const Script &script = GetScriptAt(scriptComponent.structIndex);
				ApplyPropertyDescArray(*script.reflexStruct, scriptComponent.data, desc.properties);
			}
			break;
		};

		default:;
	}
}

EntityDesc GetEntityDesc(Engine &engine, ID entityId)
{
	const Entity &entity = GetEntity(entityId);
	EntityDesc entityDesc = {
		.id      = entity.id,
		.name    = entity.name,
		.roomId  = entity.roomId,
		.layerId = entity.layerId,
		.pos     = entity.position,
		.scale   = entity.scale,
	};
	return entityDesc;
}

// Appends an entity and gives it its ID. Null when the array is full. Entities do not
// keep their descriptor around, so the ID comes in on its own.
static Entity *PushEntity(Scene &scene, ID entityId)
{
	if ( scene.entityCount == MAX_ENTITIES )
	{
		LOG(Warning, "Could not create entity, the entity array is full.\n");
		return nullptr;
	}

	const u32 index = scene.entityCount++;
	Entity &entity = scene.entities[index];
	entity = { .id = entityId };

	for (u32 type = 0; type < ComponentType_Count; ++type) {
		scene.entityComponentIndex[index][type] = NO_COMPONENT;
	}

	BindID(&entity.id, &entity, ReflexID_Entity);

	return &entity;
}

ID CreateEntity(Engine &engine, const EntityDesc &desc)
{
	Entity *entity = PushEntity(engine.scene, desc.id);
	if ( !entity ) {
		return {};
	}

	entity->name = desc.name;
	entity->roomId = desc.roomId;
	entity->layerId = desc.layerId;
	entity->activity = GetRoomActivity(engine, desc.roomId);
	entity->visible = true;
	EntitySetPosition(*entity, desc.pos);
	entity->scale = desc.scale;

	const ID entityId = entity->id;
	for (u32 i = 0; i < desc.components.count; ++i) {
		AddComponent(engine, entityId, desc.components[i]);
	}

	return entityId;
}

static EntityDesc EntityDescFromBin(const BinEntityDesc &desc, ComponentDescPool &componentPool, PropertyDescPool &propertyPool)
{
	EntityDesc entityDesc = {
		.id = desc.id,
		.name = desc.name,
		.roomId = desc.roomId,
		.layerId = desc.layerId,
		.pos = desc.pos,
		.scale = desc.scale,
		.components = AllocEmptyArray(componentPool, ComponentType_Count),
	};

	ComponentDescArray &components = entityDesc.components;

	if ( desc.components & Component_Model )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Model) ) {
			const ModelComponent model = { .materialId = desc.materialId, .geometryType = desc.geometryType };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Model), &model, propertyPool);
		}
	}

	if ( desc.components & Component_Sprite )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Sprite) ) {
			const SpriteComponent sprite = { .spriteId = desc.spriteId };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Sprite), &sprite, propertyPool);
		}
	}

	if ( desc.components & Component_Light )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Light) ) {
			const LightComponent light = {
				.type = desc.lightType,
				.color = desc.lightColor,
				.intensity = desc.lightIntensity,
				.radius = desc.lightRadius,
				.zOffset = desc.lightZOffset,
			};
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Light), &light, propertyPool);
		}
	}

	if ( desc.components & Component_Particles )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Particles) ) {
			const ParticlesComponent particles = { .effectId = desc.particlesEffectId, .playOnStart = desc.particlesPlayOnStart, .prewarm = desc.particlesPrewarm };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Particles), &particles, propertyPool);
		}
	}

	if ( desc.components & Component_Collider )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Collider) ) {
			const ColliderComponent collider = { .size = desc.colliderSize, .offset = desc.colliderOffset, .solid = desc.colliderSolid };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Collider), &collider, propertyPool);
		}
	}

	if ( desc.components & Component_CameraRegion )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_CameraRegion) ) {
			const CameraRegionComponent region = { .size = desc.cameraRegionSize, .offset = desc.cameraRegionOffset };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_CameraRegion), &region, propertyPool);
		}
	}

	if ( desc.components & Component_Trigger )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Trigger) ) {
			const TriggerComponent trigger = { .size = desc.triggerSize };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Trigger), &trigger, propertyPool);
		}
	}

	if ( desc.components & Component_Rope )
	{
		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Rope) ) {
			const RopeComponent rope = { .segmentCount = desc.ropeSegmentCount, .segmentLength = desc.ropeSegmentLength, .spriteId = desc.ropeSprite, .spritePerSegment = desc.ropeSpritePerSegment };
			component->properties = MakePropertyDescArray(*ComponentReflexStruct(ComponentType_Rope), &rope, propertyPool);
		}
	}

	if ( desc.components & Component_Script )
	{
		const BinScriptDesc &binScript = desc.script;
		const u32 propertyCount = Min(binScript.propertyCount, (u32)ARRAY_COUNT(binScript.properties));

		if ( ComponentDesc *component = PushComponentDesc(components, ComponentType_Script) )
		{
			component->scriptName = binScript.name;

			PropertyDescArray &properties = component->properties;
			properties = AllocArray(propertyPool, propertyCount);

			for (u32 p = 0; p < propertyCount; ++p)
			{
				const BinScriptPropertyDesc &binProperty = binScript.properties[p];

				PropertyDesc &property = properties[p];
				property.name = binProperty.name;
				property.type = binProperty.type;
				MemCopy(property.value, binProperty.value, sizeof(property.value));
			}
		}
	}

	return entityDesc;
}

ID CreateEntity(Engine &engine, const BinEntityDesc &desc)
{
	Scratch scratch;
	ComponentDescPool componentPool = { .arena = &scratch.arena };
	PropertyDescPool propertyPool = { .arena = &scratch.arena };

	const EntityDesc entityDesc = EntityDescFromBin(desc, componentPool, propertyPool);
	return CreateEntity(engine, entityDesc);
}

void RemoveEntity(Engine &engine, ID id)
{
	if (id)
	{
		for (u32 type = 0; type < ComponentType_Count; ++type) {
			RemoveComponent(engine, id, (ComponentType)type);
		}

		GetEntity(id).id = {};
		Invalidate(id);
	}
}

ID DuplicateEntity(Engine &engine, ID entityId)
{
	Scratch scratch;
	ComponentDescPool componentPool = { .arena = &scratch.arena };
	PropertyDescPool propertyPool = { .arena = &scratch.arena };

	EntityDesc desc = GetEntityDesc(engine, entityId);
	desc.components = GatherEntityComponentDescs(engine, entityId, componentPool, propertyPool);

	desc.id = {}; // The copy is a new entity, so let the pool hand it its own ID

	return CreateEntity(engine, desc);
}


////////////////////////////////////////////////////////////////////////
// Prefab management

Prefab &GetPrefab(ID id)
{
	ASSERT( Valid(id) );
	Prefab &prefab = *((Prefab*)GetObject(id));
	return prefab;
}

u16 GetPrefabIndex(const Scene &scene, ID id)
{
	const Prefab &prefab = GetPrefab(id);
	const u16 index = (u16)(&prefab - scene.prefabs);
	ASSERT( index < scene.prefabCount );
	return index;
}

// Appends a prefab and gives it its ID. Null when the array is full. Prefabs do not
// keep their descriptor around, so the ID comes in on its own.
static Prefab *PushPrefab(Scene &scene, ID id)
{
	if ( scene.prefabCount == MAX_PREFABS )
	{
		LOG(Warning, "Could not create prefab, the prefab array is full.\n");
		return nullptr;
	}

	Prefab &prefab = scene.prefabs[scene.prefabCount++];
	prefab = { .id = id };

	BindID(&prefab.id, &prefab, ReflexID_Prefab);

	return &prefab;
}

ID CreatePrefab(Engine &engine, const PrefabDesc &desc)
{
	if ( desc.entities.count > MAX_PREFAB_ENTITIES )
	{
		LOG(Warning, "Could not create prefab <%s>, it has %u entities, more than the %u max.\n", desc.name, desc.entities.count, MAX_PREFAB_ENTITIES);
		return {};
	}

	Prefab *prefabPtr = PushPrefab(engine.scene, desc.id);
	if ( !prefabPtr ) {
		return {};
	}

	Prefab &prefab = *prefabPtr;
	prefab.name = InternString(desc.name);
	prefab.entities = AllocArray(engine.entityDescPool, desc.entities.count);

	for (u32 e = 0; e < prefab.entities.count; ++e)
	{
		EntityDesc &entity = prefab.entities[e];
		entity = desc.entities[e];

		ComponentDescArray &components = entity.components;
		const ComponentDesc *sourceComponents = components.array;

		components = AllocArray(engine.componentDescPool, components.count);

		for (u32 i = 0; i < components.count; ++i)
		{
			ComponentDesc &component = components[i];
			component = sourceComponents[i];

			PropertyDescArray &properties = component.properties;
			const PropertyDesc *source = properties.array;

			properties = AllocArray(engine.propertyPool, properties.count);
			if ( properties.array ) {
				MemCopy(properties.array, source, properties.count * sizeof(PropertyDesc));
			}
		}
	}

	return prefab.id;
}


ID CreatePrefab(Engine &engine, const BinPrefabDesc &desc)
{
	Scratch scratch;
	EntityDescPool entityPool = { .arena = &scratch.arena };
	ComponentDescPool componentPool = { .arena = &scratch.arena };
	PropertyDescPool propertyPool = { .arena = &scratch.arena };

	PrefabDesc prefabDesc = {};
	prefabDesc.id = desc.id;
	prefabDesc.name = desc.name;
	prefabDesc.entities = AllocArray(entityPool, Min(desc.entityCount, (u32)ARRAY_COUNT(desc.entities)));

	for (u32 i = 0; i < prefabDesc.entities.count; ++i)
	{
		prefabDesc.entities[i] = EntityDescFromBin(desc.entities[i], componentPool, propertyPool);
	}

	return CreatePrefab(engine, prefabDesc);
}

void RemovePrefab(Scene &scene, ID id)
{
	if (id)
	{
		// Marks only, see RemoveSprite
		GetPrefab(id).id = {};
		Invalidate(id);
	}
}

static COMPACT_REMOVE(RemovePrefabDescs)
{
	Engine &engine = GetEngine();
	Prefab &prefab = engine.scene.prefabs[index];

	for (u32 e = 0; e < prefab.entities.count; ++e)
	{
		const ComponentDescArray &components = prefab.entities[e].components;
		for (u32 i = 0; i < components.count; ++i)
		{
			FreeArray(engine.propertyPool, components[i].properties);
		}
		FreeArray(engine.componentDescPool, components);
	}
	FreeArray(engine.entityDescPool, prefab.entities);
}

void CompactPrefabs(Scene &scene)
{
	COMPACT_ARRAY_BY_ID(Prefab, scene.prefabs, scene.prefabCount, id, nullptr, RemovePrefabDescs, nullptr);
}

// Spawns every entity in the prefab, offset by atPosition, as freshly created entities
// unrelated to the template. Returns the first one, since there is no hierarchy yet to
// name a single root.
ID InstantiatePrefab(Engine &engine, ID prefabId, ID roomId, float3 atPosition)
{
	const Prefab &prefab = GetPrefab(prefabId);

	ID firstEntityId = {};
	for (u32 i = 0; i < prefab.entities.count; ++i)
	{
		EntityDesc entityDesc = prefab.entities[i];
		entityDesc.id = {}; // Each instance is a new entity, not the template's own
		entityDesc.pos = entityDesc.pos + atPosition;
		entityDesc.roomId = roomId;
		entityDesc.layerId = FitLayerToRoom(entityDesc.layerId, roomId);

		const ID entityId = CreateEntity(engine, entityDesc);
		if (i == 0) {
			firstEntityId = entityId;
		}
	}

	return firstEntityId;
}


////////////////////////////////////////////////////////////////////////
// Tile grid management

// How far does the camera need to be so that the visible
// height at 0 is the scene resolution height in world pos?
f32 GameCameraDistance()
{
	const f32 halfHeightWorldUnits = 0.5f * ART_HEIGHT / ART_PIXELS_PER_METER;
	return halfHeightWorldUnits / Tan(0.5f * GAME_CAMERA_FOVY * ToRadians);
}

f32 DepthScale(f32 depth, f32 referenceDepth)
{
	return (GameCameraDistance() - depth) / (GameCameraDistance() - referenceDepth);
}

// Backgrounds go behind every other layer. Their own depth only sorts them among themselves
f32 LayerDepth(const Layer &layer)
{
	return layer.isBackground ? LAYER_DEPTH_BACKGROUND + 0.01f * layer.depth : layer.depth;
}

void UpdateLayerTransforms(Room &room)
{
	const Layer *baseLayer = GetBaseLayer(room);
	const f32 baseDepth = baseLayer ? baseLayer->depth : 0.0f;
	const float2 roomCenter = Float2(room.pos) + 0.5f * Float2(room.size);

	for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		Layer &layer = room.layers[i];
		layer.depthOffset = {0.0f, 0.0f};
		layer.depthScale = 1.0f;

		if (baseLayer)
		{
			// Scaling about the room center keeps the layer's parallax as it was:
			// on screen it lands at (center - eye)/distance + (xy - center)/baseDistance.
			const f32 layerScale = DepthScale(LayerDepth(layer), baseDepth);
			layer.depthScale = layerScale;
			layer.depthOffset = (1.0f - layerScale) * roomCenter;
		}
	}
}

// A room spans its base layer and its collider layers together
void UpdateRoomBounds(Room &room)
{
	// An empty room sits at its origin
	int2 min = room.origin;
	int2 max = room.origin;
	bool empty = true;
	for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		const Layer &layer = room.layers[i];
		if (!layer.initialized || layer.size.x == 0 || !(layer.isBase || layer.isCollider)) {
			continue;
		}
		const int2 layerMax = layer.pos + layer.size;
		min = empty ? layer.pos : Min(min, layer.pos);
		max = empty ? layerMax : Max(max, layerMax);
		empty = false;
	}
	room.pos = min;
	room.size = { (u32)(max.x - min.x), (u32)(max.y - min.y) };

	UpdateLayerTransforms(room);
}

void UpdateLayerBounds(Layer &layer)
{
	Room &room = GetLayerRoom(layer);
	int2 min = room.origin;
	int2 max = room.origin;
	bool empty = true;
	for (u32 i = 0; i < ARRAY_COUNT(layer.cells.chunks); ++i)
	{
		for (const CellChunk *chunk = layer.cells.chunks[i]; chunk; chunk = chunk->next)
		{
			for (i32 x = 0; x < CELL_CHUNK_SIZE; ++x)
			{
				for (i32 y = 0; y < CELL_CHUNK_SIZE; ++y)
				{
					if (chunk->cells[x][y].collider == 0) {
						continue;
					}
					const int2 cellMin = room.origin + int2{ chunk->x + x, chunk->y + y };
					const int2 cellMax = cellMin + int2{1, 1};
					min = empty ? cellMin : Min(min, cellMin);
					max = empty ? cellMax : Max(max, cellMax);
					empty = false;
				}
			}
		}
	}
	layer.pos = min;
	layer.size = { (u32)(max.x - min.x), (u32)(max.y - min.y) };

	UpdateRoomBounds(room);
}

void MoveRoom(Room &room, int2 delta)
{
	room.origin = room.origin + delta;
	room.pos = room.pos + delta;
	for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		Layer &layer = room.layers[i];
		layer.pos = layer.pos + delta;
	}
	UpdateLayerTransforms(room); // The parallax pivots on the room center

	Scene &scene = GetEngine().scene;
	for (u32 i = 0; i < scene.entityCount; ++i)
	{
		Entity &entity = scene.entities[i];
		if ( entity.id && entity.roomId == room.id )
		{
			EntitySetPosition(entity, entity.position + Float3(Float2(delta), 0.0f));
		}
	}
}

ID FindRoomAt(const Scene &scene, float2 worldPos)
{
	for (u32 i = 0; i < scene.roomCount; ++i)
	{
		const Room &room = scene.rooms[i];
		const float4 bounds = RoomOuterBounds(room);
		if ( room.id && worldPos.x >= bounds.x && worldPos.x < bounds.z && worldPos.y >= bounds.y && worldPos.y < bounds.w )
		{
			return room.id;
		}
	}
	return {};
}

static bool RoomsTouch(ID roomA, ID roomB)
{
	const float4 a = RoomOuterBounds(GetRoom(roomA));
	const float4 b = RoomOuterBounds(GetRoom(roomB));
	const bool touching = a.x <= b.z && b.x <= a.z && a.y <= b.w && b.y <= a.w;
	return touching;
}

Activity GetRoomActivity(const Engine &engine, ID roomId)
{
	const Game &game = engine.game;
	const ID gameRoomId = CurrentRoomId(game);

	if ( game.runState != GameStateRunning || !gameRoomId || !roomId || roomId == gameRoomId ) {
		return Activity_Active;
	}

	if ( RoomsTouch(roomId, gameRoomId) ) return Activity_Sleepy;
	for ( u32 i = 0; i + 1 < game.roomStackDepth; ++ i ) {
		if ( RoomsTouch(roomId, game.roomStack[i]) ) return Activity_Suspended;
	}
	return Activity_Dormant;
}

void UpdateEntityActivity(Engine &engine)
{
	Scene &scene = engine.scene;
	for (u32 i = 0; i < scene.entityCount; ++i) {
		scene.entities[i].activity = GetRoomActivity(engine, scene.entities[i].roomId);
	}
}

// Layers are stored inside their room, so the address alone says which one it is
Room &GetLayerRoom(Layer &layer)
{
	Scene &scene = GetEngine().scene;
	const u64 index = (u64)((byte*)&layer - (byte*)scene.rooms) / sizeof(Room);
	ASSERT( index < scene.roomCount );
	return scene.rooms[index];
}

// A layer of another room is replaced by the base layer of this one. Entities without a
// layer or without a room keep what they have.
ID FitLayerToRoom(ID layerId, ID roomId)
{
	ID fittedId = layerId;
	if ( roomId && layerId.slot != 0 )
	{
		const bool isInRoom = Valid(layerId) && GetLayerRoom(GetLayer(layerId)).id == roomId;
		if ( !isInRoom )
		{
			const Layer *baseLayer = GetBaseLayer(GetRoom(roomId));
			fittedId = baseLayer ? baseLayer->id : NullID;
		}
	}
	return fittedId;
}

CT_ASSERT((CELL_CHUNK_SIZE & (CELL_CHUNK_SIZE - 1)) == 0);

// Masking instead of dividing rounds towards negative infinity, which is what keeps
// the chunks left of and below the origin the same size as the rest.
static int2 CellChunkOrigin(int2 coord)
{
	const int2 origin = { coord.x & ~(CELL_CHUNK_SIZE - 1), coord.y & ~(CELL_CHUNK_SIZE - 1) };
	return origin;
}

static u32 CellChunkBucket(int2 origin)
{
	const u32 bucket = HashFNV(&origin, sizeof(origin)) % ARRAY_COUNT(CellGrid::chunks);
	return bucket;
}

// Chunk lookups and edits below take room-local coordinates
const CellChunk *FindCellChunk(const Layer &layer, int2 coord)
{
	const int2 origin = CellChunkOrigin(coord);
	const CellChunk *chunk = layer.cells.chunks[CellChunkBucket(origin)];
	while (chunk && (chunk->x != origin.x || chunk->y != origin.y)) {
		chunk = chunk->next;
	}
	return chunk;
}

CellChunk &GetCellChunk(Engine &engine, Layer &layer, int2 coord)
{
	if ( const CellChunk *found = FindCellChunk(layer, coord) ) {
		return *(CellChunk*)found;
	}

	CellChunkPool &pool = engine.cellChunks;
	CellChunk *chunk = pool.firstFree;
	if (chunk) {
		pool.firstFree = chunk->next;
	} else {
		chunk = PushStruct(pool.arena, CellChunk);
	}

	const int2 origin = CellChunkOrigin(coord);
	CellChunk *&bucket = layer.cells.chunks[CellChunkBucket(origin)];
	*chunk = { .next = bucket, .x = origin.x, .y = origin.y };
	bucket = chunk;

	return *chunk;
}

static void FreeCellChunk(Engine &engine, CellChunk *chunk)
{
	chunk->next = engine.cellChunks.firstFree;
	engine.cellChunks.firstFree = chunk;
}

static void FreeCellChunks(Engine &engine, Layer &layer)
{
	for (u32 i = 0; i < ARRAY_COUNT(layer.cells.chunks); ++i)
	{
		CellChunk *chunk = layer.cells.chunks[i];
		while (chunk)
		{
			CellChunk *next = chunk->next;
			FreeCellChunk(engine, chunk);
			chunk = next;
		}
		layer.cells.chunks[i] = nullptr;
	}
	layer.pos = {};
	layer.size = {};
}

static void RemoveCellChunk(Engine &engine, Layer &layer, CellChunk *chunk)
{
	CellChunk **link = &layer.cells.chunks[CellChunkBucket(int2{chunk->x, chunk->y})];
	while (*link != chunk) {
		link = &(*link)->next;
	}
	*link = chunk->next;
	FreeCellChunk(engine, chunk);
}

// Both members of Cell are four bytes wide and zero when empty, so the collider view
// is enough to set and test either kind.
// Returns whether a cell was filled or emptied, which is when the layer bounds can
// have changed. Replacing one tile with another leaves them as they were.
static bool SetGridCell(Engine &engine, Layer &layer, int2 coord, u32 value)
{
	if (value != 0)
	{
		CellChunk &chunk = GetCellChunk(engine, layer, coord);
		u32 &cell = chunk.cells[coord.x - chunk.x][coord.y - chunk.y].collider;
		const bool wasEmpty = cell == 0;
		cell = value;
		return wasEmpty;
	}
	else if ( CellChunk *chunk = (CellChunk*)FindCellChunk(layer, coord) )
	{
		if (chunk->cells[coord.x - chunk->x][coord.y - chunk->y].collider == 0) {
			return false;
		}
		chunk->cells[coord.x - chunk->x][coord.y - chunk->y].collider = 0;

		bool empty = true;
		for (u32 x = 0; x < CELL_CHUNK_SIZE && empty; ++x) {
			for (u32 y = 0; y < CELL_CHUNK_SIZE && empty; ++y) {
				empty = chunk->cells[x][y].collider == 0;
			}
		}
		if (empty) {
			RemoveCellChunk(engine, layer, chunk);
		}
		return true;
	}
	return false;
}

float2 GetWorld2DCoord(const Engine &engine, const Camera &camera, int2 pixelCoord)
{
	const Window &window = GetWindow();
	const uint2 windowSize = { window.width, window.height };
	const float2 uvCoords = {(f32)pixelCoord.x/windowSize.x, 1.0f - (f32)pixelCoord.y/windowSize.y};
	const float2 ndcCoords = 2.0f * uvCoords - float2{1.0f, 1.0f};
	const f32 aspect = (f32)windowSize.x / (f32)windowSize.y;
	const float2 scale = {camera.height * aspect, camera.height};
	const float2 worldCoords = scale * ndcCoords + float2{camera.position.x, camera.position.y};
	return worldCoords;
}

int2 GetGridTileCoord(const Engine &engine, const Camera &camera, int2 pixelCoord)
{
	const float2 worldCoords = GetWorld2DCoord(engine, camera, pixelCoord);
	const f32 cellWorldSize = TILE_SIZE_PIXELS / ART_PIXELS_PER_METER;
	const int2 res = {(i32)Floor(worldCoords.x / cellWorldSize), (i32)Floor(worldCoords.y / cellWorldSize)};
	//LOG(Debug, "Tile coord: (%f, %f)\n", uvCoords.x, uvCoords.y);
	//LOG(Debug, "Tile coord: (%d, %d)\n", res.x, res.y);
	return res;
}

void SetGridTileAtCoord(Engine &engine, Layer &layer, u32 collider, int2 coord)
{
	const int2 localCoord = coord - GetLayerRoom(layer).origin;
	if ( SetGridCell(engine, layer, localCoord, collider) ) {
		UpdateLayerBounds(layer);
	}
}

void SetGridTileAtCoord(Engine &engine, Layer &layer, ID spriteId, int2 coord)
{
	const int2 localCoord = coord - GetLayerRoom(layer).origin;
	if ( SetGridCell(engine, layer, localCoord, spriteId.slot) ) {
		UpdateLayerBounds(layer);
	}
}

static int2 WorldPosToGridCoord(float2 worldPos)
{
	const f32 cellWorldSize = TILE_SIZE_PIXELS / ART_PIXELS_PER_METER;
	return int2{ (i32)Floor(worldPos.x / cellWorldSize), (i32)Floor(worldPos.y / cellWorldSize) };
}

static u32 GetRoomColliderAtGridCoord(const Room &room, int2 coord)
{
	const int2 localCoord = coord - room.origin;

	for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		const Layer &layer = room.layers[i];
		if (!layer.initialized || !layer.isCollider) continue;

		const CellChunk *chunk = FindCellChunk(layer, localCoord);
		if (!chunk) continue;

		u32 coord_x = localCoord.x - chunk->x;
		u32 coord_y = localCoord.y - chunk->y;
		if ( chunk->cells[coord_x][coord_y].collider != 0 )
		{
			return chunk->cells[coord_x][coord_y].collider;
		}
	}
	return 0;
}

static u32 GetColliderAtGridCoord(Scene &scene, int2 coord)
{
	for (u32 roomIndex = 0; roomIndex < scene.roomCount; ++roomIndex)
	{
		if ( const u32 collider = GetRoomColliderAtGridCoord(scene.rooms[roomIndex], coord) )
		{
			return collider;
		}
	}
	return 0;
}

// Ladder tops can be stood on too
static bool IsWalkableCollider(u32 collider)
{
	return collider == COLLIDER_SOLID || collider == COLLIDER_PLATFORM || collider == COLLIDER_LADDER;
}

// Drops down each column, left to right, onto the first walkable collider.
// Scanning from the top avoids pockets sealed inside the ground.
float2 FindSpawnPosition(ID roomId)
{
	const Room &room = GetRoom(roomId);
	const f32 cellWorldSize = TILE_SIZE_PIXELS / ART_PIXELS_PER_METER;

	const int2 minCoord = room.pos + int2{2, 0}; // small margin in X
	const int2 maxCoord = room.pos + room.size;
	for (i32 x = minCoord.x; x < maxCoord.x; ++x)
	{
		for (i32 y = maxCoord.y - 1; y >= minCoord.y; --y)
		{
			const u32 collider = GetRoomColliderAtGridCoord(room, int2{x, y});
			if ( collider == 0 ) {
				continue;
			}
			if ( IsWalkableCollider(collider) && y + 1 < maxCoord.y ) {
				return cellWorldSize * Float2(int2{x, y + 1});
			}
			break;
		}
	}

	LOG(Warning, "FindSpawnPosition: room \"%s\" has no cell over a walkable collider.\n", room.name);
	return cellWorldSize * Float2(room.pos);
}

u32 GetColliderAtWorldPos(float2 worldPos)
{
	Engine &engine = GetEngine();
	return GetColliderAtGridCoord(engine.scene, WorldPosToGridCoord(worldPos));
}

static bool BoxesOverlap(float2 minA, float2 sizeA, float2 minB, float2 sizeB)
{
	return minA.x < minB.x + sizeB.x && minB.x < minA.x + sizeA.x &&
	       minA.y < minB.y + sizeB.y && minB.y < minA.y + sizeA.y;
}

bool FindSolidEntityTop(float2 pos, float2 size, f32 &top)
{
	const Scene &scene = GetEngine().scene;
	bool found = false;
	const u32 count = scene.componentPools[ComponentType_Collider].count;
	for (u32 i = 0; i < count; ++i)
	{
		const ColliderComponent &collider = scene.colliderComponents[i];
		if ( collider.solid )
		{
			const Entity &entity = GetEntity(collider.entityId);
			const float2 entityPos = entity.position.xy + collider.offset;
			if ( entity.activity == Activity_Active && BoxesOverlap(pos, size, entityPos, collider.size) )
			{
				const f32 entityTop = entityPos.y + collider.size.y;
				top = found ? Max(top, entityTop) : entityTop;
				found = true;
			}
		}
	}
	return found;
}

// pos is the box's bottom-left corner, size its width/height (same convention as DrawBox).
// Tiles the box only touches at an edge count as colliding.
bool IsColliderInBox(float2 pos, float2 size, u32 collider)
{
	Engine &engine = GetEngine();
	const int2 minCoord = WorldPosToGridCoord(pos);
	const int2 maxCoord = WorldPosToGridCoord(pos + size);

	for (i32 y = minCoord.y; y <= maxCoord.y; ++y)
	{
		for (i32 x = minCoord.x; x <= maxCoord.x; ++x)
		{
			if (GetColliderAtGridCoord(engine.scene, int2{x, y}) == collider)
				return true;
		}
	}
	f32 top = 0.0f;
	return collider == COLLIDER_SOLID && FindSolidEntityTop(pos, size, top);
}



Layer &GetLayer(ID id)
{
	ASSERT( Valid(id) );
	Layer &layer = *((Layer*)GetObject(id));
	return layer;
}

u32 CreateLayer(Room &room, const LayerDesc &desc)
{
	u32 index = U32_MAX;

	if ( room.layerCount < ARRAY_COUNT(room.layers) )
	{
		for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
		{
			Layer &layer = room.layers[i];
			if (!layer.initialized)
			{
				room.layerCount++;
				layer.initialized = true;
				layer.id = desc.id;
				layer.name = desc.name;
				layer.isBase = desc.isBase;
				layer.visible = desc.visible;
				layer.isCollider = desc.isCollider;
				layer.isBackground = desc.isBackground;
				layer.depth = desc.depth;
				index = i;

				BindID(&layer.id, &layer, ReflexID_Layer);
				UpdateLayerTransforms(room);
				break;
			}
		}
	}

	return index;
}

void RemoveLayer(Room &room, u32 index)
{
	if ( index < ARRAY_COUNT(room.layers) )
	{
		Layer &layer = room.layers[index];
		// The base layer sets the room size and the parallax reference, so it always stays.
		if (layer.initialized && !layer.isBase)
		{
			Invalidate(layer.id);
			FreeCellChunks(GetEngine(), layer);
			layer = {};
			room.layerCount--;
			UpdateRoomBounds(room);
		}
	}
}

u32 MoveLayer(Room &room, u32 index, i32 delta)
{
	if ( delta == 0 || index >= ARRAY_COUNT(room.layers) ) return index;
	if ( !room.layers[index].initialized ) return index;

	const i32 slotCount = (i32)ARRAY_COUNT(room.layers);
	for (i32 i = (i32)index + delta; i >= 0 && i < slotCount; i += delta)
	{
		Layer &neighbour = room.layers[i];
		if (!neighbour.initialized) continue;

		const Layer moved = room.layers[index];
		const f32 neighbourDepth = neighbour.depth;
		room.layers[index] = neighbour;
		room.layers[index].depth = moved.depth;
		neighbour = moved;
		neighbour.depth = neighbourDepth;

		index = (u32)i;
		break;
	}

	for (i32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		Layer &layer = room.layers[i];
		if (layer.initialized)
		{
			SetObject(layer.id, &layer);
		}
	}

	UpdateLayerTransforms(room);

	return index; // Already at the end it was asked to move towards
}

const Layer *GetBaseLayer(const Room &room)
{
	for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
	{
		const Layer &layer = room.layers[i];
		if (layer.initialized && layer.isBase) return &layer;
	}
	return nullptr;
}

float2 LayerSize(const Layer &layer)
{
	const float2 res = Float2(layer.size);
	return res;
}

float4 RoomOuterBounds(const Room &room)
{
	const float4 res = Float4(Float2(room.pos), Float2(room.pos + room.size));
	return res;
}

float4 RoomInnerBounds(const Room &room)
{
	const float4 res = Float4(Float2(room.pos + int2{2,2}), Float2(room.pos + room.size) - float2{2, 2});
	return res;
}

// Appends a room and gives it its ID. Null when the array is full. Rooms do not keep
// their descriptor around, so the ID comes in on its own.
static Room *PushRoom(Scene &scene, ID id)
{
	if ( scene.roomCount == MAX_ROOMS )
	{
		LOG(Warning, "Could not create room, the room array is full.\n");
		return nullptr;
	}

	Room &room = scene.rooms[scene.roomCount++];
	room = { .id = id };

	BindID(&room.id, &room, ReflexID_Room);

	return &room;
}

// An empty room, with the two layers every room starts with
ID CreateRoom(Engine &engine)
{
	const RoomDesc desc = {
		.name = "Room",
		.layers = {
			{ .name = "Layer", .isBase = true, .visible = true },
			{ .name = "Colliders", .visible = true, .isCollider = true, .depth = -1.0f },
		},
		.layerCount = 2,
	};
	return CreateRoom(engine, desc);
}

ID CreateRoom(Engine &engine, const RoomDesc &desc)
{
	Room *roomPtr = PushRoom(engine.scene, desc.id);
	if ( !roomPtr ) {
		return {};
	}

	Room &room = *roomPtr;
	room.name = InternString(desc.name);

	for (u32 l = 0; l < desc.layerCount; ++l)
	{
		LayerDesc layerDesc = desc.layers[l];
		layerDesc.name = InternString(layerDesc.name);

		const u32 index = CreateLayer(room, layerDesc);
		if (index == U32_MAX) {
			continue;
		}

		// Saved tiles are in world cells, which are local ones while the origin is zero
		Layer &layer = room.layers[index];
		if (layerDesc.isCollider) {
			for (u32 t = 0; t < layerDesc.tileCount; ++t) {
				const TileDesc &tile = layerDesc.tiles[t];
				SetGridCell(engine, layer, {tile.x, tile.y}, tile.collider);
			}
		}
		else
		{
			for (u32 t = 0; t < layerDesc.tileCount; ++t) {
				const TileDesc &tile = layerDesc.tiles[t];
				if ( tile.spriteId.slot != 0 && !Valid(tile.spriteId) ) {
					LOG(Warning, "Layer <%s> has a tile at (%d, %d) referring to sprite ID %u, which does not exist.\n",
							layerDesc.name, tile.x, tile.y, tile.spriteId.slot);
					continue;
				}
				SetGridCell(engine, layer, {tile.x, tile.y}, tile.spriteId.slot);
			}
		}

		UpdateLayerBounds(layer);
	}

	return room.id;
}

ID CreateRoom(Engine &engine, const BinRoom &binRoom)
{
	const BinRoomDesc &bin = *binRoom.desc;

	RoomDesc desc = {};
	desc.id = bin.id;
	desc.name = bin.name;

	for (u32 l = 0; l < bin.layerCount && l < ARRAY_COUNT(desc.layers); ++l)
	{
		const BinLayerDesc &ld = bin.layers[l];
		desc.layers[desc.layerCount++] = {
			.id = ld.id,
			.name = ld.name,
			.isBase = ld.isBase != 0,
			.visible = ld.visible != 0,
			.isCollider = ld.isCollider != 0,
			.isBackground = ld.isBackground != 0,
			.depth = ld.depth,
			.tiles = binRoom.tiles[l],
			.tileCount = ld.tiles.size / (u32)sizeof(TileDesc),
		};
	}

	return CreateRoom(engine, desc);
}

void SetDefaultRoom(Engine &engine, ID roomId)
{
	if (roomId)
	{
		Engine &engine = GetEngine();
		Scene &scene = engine.scene;
		scene.defaultRoomId = roomId;
	}
}

void RemoveRoom(Engine &engine, ID id)
{
	// Marks only, see RemoveEntity
	if (id)
	{
		Room &room = GetRoom(id);

		for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
		{
			if (room.layers[i].initialized) {
				Invalidate(room.layers[i].id);
				FreeCellChunks(engine, room.layers[i]);
			}
		}

		Scene &scene = engine.scene;
		for (u32 i = 0; i < scene.entityCount; ++i)
		{
			if ( scene.entities[i].roomId == id ) {
				scene.entities[i].roomId = {};
			}
		}

		room.id = {};
		Invalidate(id);
	}
}

void SceneCreate(Engine &engine)
{
	ID roomId = CreateRoom(engine);
	engine.scene.ambientLight = Float3(1.0f);
	engine.scene.defaultRoomId = roomId;
}

void SceneClean(Engine &engine)
{
	ASSERT( engine.game.runState == GameStateStopped || engine.game.runState == GameStateStarting );

	WaitDeviceIdle(gpu);

	Graphics &gfx = engine.gfx;
	Scene &scene = engine.scene;
	Audio &audio = engine.audio;

	AudioStopAll(audio);
	ClearParticles(scene);

	if (DataArenaPop(engine))
	{
	}

	// Mark everything the scene owns
	for (u16 i = 0; i < gfx.textureCount; ++i) {
		if ( !(gfx.textures[i].flags & AssetFlag_Builtin) ) {
			RemoveTexture(gfx, gfx.textures[i].id);
		}
	}
	for (u16 i = 0; i < gfx.materialCount; ++i) {
		if ( !(gfx.materials[i].flags & AssetFlag_Builtin) ) {
			RemoveMaterial(gfx, gfx.materials[i].id);
		}
	}
	for (u16 i = 0; i < gfx.fontCount; ++i) {
		if ( !(gfx.fonts[i].flags & AssetFlag_Builtin) ) {
			RemoveFont(gfx, gfx.fonts[i].id);
		}
	}
	for (u16 i = 0; i < scene.roomCount; ++i) {
		RemoveRoom(engine, scene.rooms[i].id);
	}
	for (u16 i = 0; i < scene.entityCount; ++i) {
		RemoveEntity(engine, scene.entities[i].id);
	}
	for (u16 i = 0; i < scene.spriteCount; ++i) {
		RemoveSprite(scene, scene.sprites[i].id);
	}
	for (u16 i = 0; i < scene.particleEffectCount; ++i) {
		if ( !IsBuiltin(scene.particleEffects[i].id) ) {
			RemoveParticleEffect(scene, scene.particleEffects[i].id);
		}
	}
	for (u16 i = 0; i < scene.prefabCount; ++i) {
		RemovePrefab(scene, scene.prefabs[i].id);
	}
	for (u16 i = 0; i < audio.soundCount; ++i) {
		RemoveSound(audio.sounds[i].id);
	}
	for (u32 i = 0; i < audio.musicCount; ++i) {
		DestroyMusic(audio.musics[i].id);
	}

	// Compaction after removal
	CompactRooms(engine.scene);
	CompactEntities(engine.scene);
	CompactSprites(engine.scene);
	CompactParticleEffects(engine.scene);
	CompactPrefabs(engine.scene);
	CompactMaterials(engine.gfx);
	CompactTextures(engine.gfx);
	CompactFonts(engine.gfx);
	CompactAudio(engine.audio);

	PackageClose(engine);
	engine.game.sceneTxtPath = {};

	engine.gfx.shouldUpdateMaterials = true;
	engine.gfx.shouldUpdateMaterialBindGroups = true;
}

