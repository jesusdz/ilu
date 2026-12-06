
#define GAME_API static

GAME_API
Entity &GetSelf()
{
	Game &game = GetGame();
	Entity &entity = GetEntity(game.currentEntity);
	return entity;
}

// The entity entering or exiting the region, only valid inside OnTriggerEnter/OnTriggerExit
GAME_API
Entity &GetOther()
{
	Game &game = GetGame();
	Entity &entity = GetEntity(game.otherEntity);
	return entity;
}

GAME_API
const GameInput &GetInput()
{
	return GetGame().input;
}

GAME_API
ID GetEntitySprite(ID entityId)
{
	return EntitySpriteId(GetEngine().scene, entityId);
}

GAME_API
void SetEntitySprite(ID entityId, ID spriteId)
{
	Engine &engine = GetEngine();
	if ( !HasComponents(engine.scene, entityId, Component_Sprite) ) {
		AddComponent(engine, entityId, ComponentType_Sprite);
	}
	GetSprite(engine.scene, entityId).spriteId = spriteId;
}

GAME_API
SpriteComponent &GetSpriteComponent(ID entityId)
{
	return GetSprite(GetEngine().scene, entityId);
}

GAME_API
ColliderComponent &GetColliderComponent(ID entityId)
{
	return GetCollider(GetEngine().scene, entityId);
}

GAME_API
u32 GetCameraRegionCount()
{
	return GetEngine().scene.componentPools[ComponentType_CameraRegion].count;
}

GAME_API
const CameraRegionComponent &GetCameraRegion(u32 index)
{
	const Scene &scene = GetEngine().scene;
	ASSERT( index < scene.componentPools[ComponentType_CameraRegion].count );
	return scene.cameraRegionComponents[index];
}

GAME_API
bool FindRopeNode(float2 pos, f32 radius, ID &ropeId, u32 &node)
{
	const Scene &scene = GetEngine().scene;
	f32 bestDistance = radius;
	bool found = false;

	const u32 ropeCount = scene.componentPools[ComponentType_Rope].count;
	for (u32 i = 0; i < ropeCount; ++i)
	{
		const RopeComponent &rope = scene.ropeComponents[i];
		if ( GetEntity(rope.entityId).activity != Activity_Active ) { continue; }

		for (u32 k = 1; k < rope.nodeCount; ++k)
		{
			const f32 distance = Length(rope.nodes[k] - pos);
			if ( distance <= bestDistance )
			{
				bestDistance = distance;
				ropeId = rope.entityId;
				node = k;
				found = true;
			}
		}
	}
	return found;
}

GAME_API
float2 GetRopeNodePosition(ID ropeId, u32 node)
{
	const Scene &scene = GetEngine().scene;
	const RopeComponent &rope = *(const RopeComponent*)GetComponentSlot(scene, ropeId, ComponentType_Rope);
	ASSERT( node < rope.nodeCount );
	return rope.nodes[node];
}

GAME_API
float2 GetRopeNodeVelocity(ID ropeId, u32 node)
{
	const Scene &scene = GetEngine().scene;
	const RopeComponent &rope = *(const RopeComponent*)GetComponentSlot(scene, ropeId, ComponentType_Rope);
	ASSERT( node < rope.nodeCount );
	return (1.0f / SIMULATE_SECONDS) * (rope.nodes[node] - rope.prevNodes[node]);
}

GAME_API
void SetRopeNodeInvMass(ID ropeId, u32 node, f32 invMass)
{
	RopeComponent &rope = *(RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	ASSERT( node > 0 && node < rope.nodeCount );
	rope.invMasses[node] = invMass;
}

GAME_API
void AddRopeNodeAcceleration(ID ropeId, u32 node, float2 acceleration)
{
	RopeComponent &rope = *(RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	ASSERT( node > 0 && node < rope.nodeCount );
	rope.accelerations[node] = rope.accelerations[node] + acceleration;
}

GAME_API
f32 GetScenePixelsPerMeter()
{
	return GetEngine().gfx.renderTargets.scenePixelsPerMeter;
}

GAME_API
void SetCamera(const Camera &camera)
{
	Engine &engine = GetEngine();
	engine.gfx.camera = camera;
}

GAME_API
ID GetDefaultRoomId()
{
	return GetEngine().scene.defaultRoomId;
}

// Game state

GAME_API
f32 GetDeltaSeconds()
{
	return GetGame().deltaSeconds;
}

GAME_API
ID GetCurrentRoomId()
{
	return GetGame().roomId;
}

GAME_API
void SetRoom(ID roomId)
{
	GetGame().nextRoomId = roomId;
}

// Nullable counterpart to GetEntity, which asserts. Game code holds an ID across frames
// and has to cope with the entity going away.
GAME_API
Entity *TryGetEntity(ID entityId)
{
	Entity *ent = nullptr;
	if ( entityId ) {
		ent = &GetEntity(entityId);
	}
	return ent;
}

GAME_API
u32 PlayAudioClip(ID clipId)
{
	Engine &engine = GetEngine();
	u32 ret = PlayAudioClip(engine.audio, clipId);
	return ret;
}

GAME_API
void PlayMusic(ID musicId)
{
	Engine &engine = GetEngine();
	MusicPlay(engine, musicId);
}

