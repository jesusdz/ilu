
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
const GameInput &GetGuiInput()
{
	return GetGame().guiInput;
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
bool FindRopePoint(float2 pos, f32 radius, ID &ropeId, f32 &ropeDistance)
{
	const Scene &scene = GetEngine().scene;
	f32 bestDistance = radius;
	bool found = false;

	const u32 ropeCount = scene.componentPools[ComponentType_Rope].count;
	for (u32 i = 0; i < ropeCount; ++i)
	{
		const RopeComponent &rope = scene.ropeComponents[i];
		if ( GetEntity(rope.entityId).activity != Activity_Active ) { continue; }
		const f32 segmentLength = RopeSegmentLength(rope);
		if ( rope.nodeCount < 2 || segmentLength <= 0.0f ) { continue; }

		for (u32 k = 0; k + 1 < rope.nodeCount; ++k)
		{
			const float2 a = rope.nodes[k];
			const float2 ab = rope.nodes[k + 1] - a;
			const f32 lengthSquared = Dot(ab, ab);
			const f32 t = lengthSquared > 0.0f ? Clamp(Dot(pos - a, ab) / lengthSquared, 0.0f, 1.0f) : 0.0f;
			const f32 along = Max((k + t) * segmentLength, segmentLength);
			const f32 distance = Length(RopePointAt(rope, rope.nodes, along) - pos);
			if ( distance <= bestDistance )
			{
				bestDistance = distance;
				ropeId = rope.entityId;
				ropeDistance = along;
				found = true;
			}
		}
	}
	return found;
}

GAME_API
f32 GetRopeSegmentLength(ID ropeId)
{
	const RopeComponent &rope = *(const RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	return RopeSegmentLength(rope);
}

GAME_API
f32 GetRopeLength(ID ropeId)
{
	const RopeComponent &rope = *(const RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	return rope.nodeCount > 1 ? (rope.nodeCount - 1) * RopeSegmentLength(rope) : 0.0f;
}

GAME_API
float2 GetRopePoint(ID ropeId, f32 distance)
{
	const RopeComponent &rope = *(const RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	ASSERT( rope.nodeCount > 0 );
	return RopePointAt(rope, rope.nodes, distance);
}

GAME_API
float2 GetRopeVelocity(ID ropeId, f32 distance)
{
	const RopeComponent &rope = *(const RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	ASSERT( rope.nodeCount > 0 );
	const float2 point = RopePointAt(rope, rope.nodes, distance);
	const float2 prevPoint = RopePointAt(rope, rope.prevNodes, distance);
	return (1.0f / SIMULATE_SECONDS) * (point - prevPoint);
}

GAME_API
void HoldRope(ID ropeId, f32 distance, f32 invMass, float2 acceleration)
{
	RopeComponent &rope = *(RopeComponent*)GetComponentSlot(GetEngine().scene, ropeId, ComponentType_Rope);
	rope.gripped = true;
	rope.gripDistance = distance;
	rope.gripInvMass = invMass;
	rope.gripAcceleration = rope.gripAcceleration + acceleration;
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

// Game state

GAME_API
f32 GetDeltaSeconds()
{
	return GetGame().deltaSeconds;
}


////////////////////////////////////////////////////////////////////////
// Rooms

GAME_API
ID GetDefaultRoomId()
{
	return GetEngine().scene.defaultRoomId;
}

GAME_API
ID GetCurrentRoomId()
{
	return CurrentRoomId(GetGame());
}

GAME_API
void SetRoom(ID roomId)
{
	RoomRequest(GetGame(), RoomRequest_Set, roomId);
}

GAME_API
void PushRoom(ID roomId)
{
	RoomRequest(GetGame(), RoomRequest_Push, roomId);
}

GAME_API
void PopRoom()
{
	RoomRequest(GetGame(), RoomRequest_Pop, NullID);
}

GAME_API
void ResetRoomStack(ID roomId)
{
	RoomRequest(GetGame(), RoomRequest_Reset, roomId);
}

GAME_API
u32 GetRoomStackDepth()
{
	return GetGame().roomStackDepth;
}

GAME_API
Room &GetRoom()
{
	return GetRoom(GetCurrentRoomId());
}


////////////////////////////////////////////////////////////////////////
// Transitions

GAME_API
void BeginTransition(const Transition &transition)
{
	Game &game = GetGame();
	game.transition = transition;
	game.transitionPhase = TransitionPhase_Out;
}

GAME_API
void EndTransition()
{
	Game &game = GetGame();
	if ( game.transitionPhase == TransitionPhase_Covered )
	{
		game.transitionPhase = TransitionPhase_In;
	}
}

GAME_API
bool IsTransitioning()
{
	const Game &game = GetGame();
	return game.transitionPhase != TransitionPhase_Idle;
}


////////////////////////////////////////////////////////////////////////
// Audio

GAME_API
void SetMasterVolume(f32 volume)
{
	AudioSetMasterVolume(volume);
}

GAME_API
void SetMusicVolume(f32 volume)
{
	AudioSetMusicVolume(volume);
}

GAME_API
void SetSoundVolume(f32 volume)
{
	AudioSetSoundVolume(volume);
}

GAME_API
u32 PlaySound(ID soundId)
{
	Engine &engine = GetEngine();
	u32 ret = PlaySound(engine.audio, soundId);
	return ret;
}

GAME_API
void PlayMusic(ID musicId)
{
	Engine &engine = GetEngine();
	MusicPlay(engine.audio, musicId);
}

GAME_API
void StopMusic()
{
	Engine &engine = GetEngine();
	MusicStop(engine.audio);
}

GAME_API
void FadeMusic(f32 volume, f32 seconds)
{
	Engine &engine = GetEngine();
	MusicFade(volume, seconds);
}


////////////////////////////////////////////////////////////////////////
// Entity management

GAME_API
ID InstantiatePrefab(ID prefabId, ID roomId, float3 atPosition = {})
{
	if ( !Valid(prefabId) ) {
		LOG(Warning, "InstantiatePrefab: prefab ID %u does not exist.\n", prefabId.slot);
		return {};
	}
	Engine &engine = GetEngine();
	return InstantiatePrefab(engine, prefabId, roomId, atPosition);
}

GAME_API
ID InstantiatePrefab(ID prefabId, float3 atPosition = {})
{
	return InstantiatePrefab(prefabId, NullID, atPosition);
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
void RemoveEntity(ID entity)
{
	Engine &engine = GetEngine();
	RemoveEntity(engine, entity);
}


////////////////////////////////////////////////////////////////////////
// Graphics

GAME_API
void ShowFog(bool show)
{
	GetGame().showFog = show;
}


////////////////////////////////////////////////////////////////////////
// Gui

constexpr float2 Gui_TopLeft      = {0.0f, 0.0f};
constexpr float2 Gui_TopCenter    = {0.5f, 0.0f};
constexpr float2 Gui_TopRight     = {1.0f, 0.0f};
constexpr float2 Gui_CenterLeft   = {0.0f, 0.5f};
constexpr float2 Gui_Center       = {0.5f, 0.5f};
constexpr float2 Gui_CenterRight  = {1.0f, 0.5f};
constexpr float2 Gui_BottomLeft   = {0.0f, 1.0f};
constexpr float2 Gui_BottomCenter = {0.5f, 1.0f};
constexpr float2 Gui_BottomRight  = {1.0f, 1.0f};

static float2 GuiTopLeftFromPivot(float2 pos, float2 size, float2 pivot)
{
	const float2 topLeft = { Round(pos.x - pivot.x * size.x), Round(pos.y - pivot.y * size.y) };
	return topLeft;
}

static GuiBox GuiCurrentBox()
{
	const Game &game = GetGame();
	GuiBox box = { {0, 0}, {(f32)ART_WIDTH, (f32)ART_HEIGHT}, Gui_TopLeft };
	if ( game.guiBoxStackDepth > 0 ) {
		box = game.guiBoxStack[game.guiBoxStackDepth - 1];
	}
	return box;
}

static float2 GuiBoxPos(float2 pos)
{
	const GuiBox box = GuiCurrentBox();
	return box.pos + box.anchor * box.size + pos;
}

static float2 GuiPosition(float2 pos, float2 size, float2 pivot)
{
	return GuiTopLeftFromPivot(GuiBoxPos(pos), size, pivot);
}

static void GuiPushBoxRaw(const GuiBox &box)
{
	Game &game = GetGame();
	if ( game.guiBoxStackDepth < GUI_BOX_STACK_SIZE ) {
		game.guiBoxStack[game.guiBoxStackDepth++] = box;
	} else {
		LOG(Warning, "GuiPushBox: the box stack is full (%u), the push is ignored.\n", GUI_BOX_STACK_SIZE);
	}
}

GAME_API
void GuiPushBox(float2 anchor)
{
	GuiBox box = GuiCurrentBox();
	box.anchor = anchor;
	GuiPushBoxRaw(box);
}

GAME_API
void GuiPushBox(float2 pos, float2 size, float2 pivot, float2 anchor)
{
	const float2 topLeft = GuiPosition(pos, size, pivot);
	GuiPushBoxRaw(GuiBox{ topLeft, size, anchor });
}

GAME_API
void GuiPopBox()
{
	Game &game = GetGame();
	if ( game.guiBoxStackDepth > 0 ) {
		game.guiBoxStackDepth--;
	} else {
		LOG(Warning, "GuiPopBox: the box stack is empty.\n");
	}
}

GAME_API
void GuiRect(float2 pos, float2 size, float2 pivot = Gui_TopLeft, float4 color = {1, 1, 1, 1}, f32 intensity = 1.0f)
{
	Graphics &gfx = GetEngine().gfx;
	pos = GuiPosition(pos, size, pivot);

	Image image = gfx.whiteImage;
	float2 uvPos = {0.5f, 0.5f};
	const float2 uvSize = {0, 0};

	if (gfx.fontAtlas.image)
	{
		image = gfx.fontAtlas.image;
		uvPos = gfx.fontAtlas.whitePixelUv;
	}

	GuiScreenQuad(image, uvPos, uvSize, pos, size, color, intensity);
}

GAME_API
void GuiSprite(ID spriteId, float2 pos, float2 pivot = Gui_TopLeft, u32 frame = 0, float4 color = {1, 1, 1, 1}, f32 intensity = 1.0f)
{
	if ( !Valid(spriteId) ) {
		return;
	}

	Graphics &gfx = GetEngine().gfx;
	const Sprite &sprite = GetSprite(spriteId);
	const Texture &texture = GetTexture(sprite.textureId);
	const Image image = GetTextureImage(gfx, sprite.textureId, gfx.pinkImage);

	const u32 lastFrame = sprite.frameCount > 0 ? sprite.frameCount - 1 : 0;
	const float2 uvSize = { (f32)sprite.size.x / texture.size.x, (f32)sprite.size.y / texture.size.y };
	const float2 uvPos = {
		(f32)sprite.pos.x / texture.size.x + Min(frame, lastFrame) * uvSize.x,
		(f32)sprite.pos.y / texture.size.y,
	};
	const float2 size = { (f32)sprite.size.x, (f32)sprite.size.y };
	pos = GuiPosition(pos, size, pivot);
	GuiScreenQuad(image, uvPos, uvSize, pos, size, color, intensity);
}

// An empty face (a builtin left out of the bake because the scene has fonts) falls back too
static const FontFace &GuiFontFace()
{
	Engine &engine = GetEngine();
	Game &game = engine.game;

	const FontFace *face = &GetFont(engine.gfx.defaultFont).face;

	if ( game.guiFontStackDepth > 0 )
	{
		const ID font = game.guiFontStack[game.guiFontStackDepth - 1];
		if ( Valid(font) && GetIDType(font) == ReflexID_Font )
		{
			const FontFace &fontFace = GetFont(font).face;
			if ( fontFace.glyphCount > 0 ) {
				face = &fontFace;
			}
		}
	}

	return *face;
}

GAME_API
void GuiPushFont(ID font)
{
	Game &game = GetGame();
	if ( game.guiFontStackDepth < GUI_FONT_STACK_SIZE ) {
		game.guiFontStack[game.guiFontStackDepth++] = font;
	} else {
		LOG(Warning, "GuiPushFont: the font stack is full (%u), the push is ignored.\n", GUI_FONT_STACK_SIZE);
	}
}

GAME_API
void GuiPopFont()
{
	Game &game = GetGame();
	if ( game.guiFontStackDepth > 0 ) {
		game.guiFontStackDepth--;
	} else {
		LOG(Warning, "GuiPopFont: the font stack is empty.\n");
	}
}

GAME_API
void GuiText(const char *text, float2 pos, float2 pivot = Gui_TopLeft, float4 color = {1, 1, 1, 1}, f32 intensity = 1.0f)
{
	Graphics &gfx = GetEngine().gfx;
	const FontFace &face = GuiFontFace();

	const float2 size = { FontTextWidth(face, text), FontTextHeight(face) };
	pos = GuiPosition(pos, size, pivot);

	FontTextCursor cursor = FontTextBegin(face, text, pos);
	FontGlyphQuad quad;
	while ( FontTextNext(cursor, quad) )
	{
		GuiScreenQuad(gfx.fontAtlas.image, quad.uvPos, quad.uvSize, quad.pos, quad.size, color, intensity);
	}
}

struct GuiButtonState
{
	bool pressed;
	bool clicked;
};

GAME_API
GuiButtonState GuiButton(const void *id, float2 pos, float2 size, float2 pivot = Gui_TopLeft)
{
	Game &game = GetGame();
	const float2 topLeft = GuiPosition(pos, size, pivot);
	GuiButtonState state = {};

	for (u32 i = 0; i < ARRAY_COUNT(game.guiInput.touches); ++i)
	{
		const GameTouch &touch = game.guiInput.touches[i];
		const bool inside =
			touch.pos.x >= topLeft.x && touch.pos.x < topLeft.x + size.x &&
			touch.pos.y >= topLeft.y && touch.pos.y < topLeft.y + size.y;

		if ( touch.button.press && inside ) {
			game.guiActiveId = id;
			game.guiActiveTouch = i;
		}

		if ( game.guiActiveId == id && game.guiActiveTouch == i )
		{
			state.pressed = touch.button.pressed && inside;
			if ( touch.button.release ) {
				state.clicked = inside;
				game.guiActiveId = nullptr;
			}
		}
	}

	return state;
}

GAME_API
bool GuiTouchMode()
{
	return GetGame().guiTouchMode;
}

GAME_API
void GuiConsumeInput()
{
	GetGame().guiConsumedInput = true;
}

GAME_API
f32 GuiTextWidth(const char *text)
{
	return FontTextWidth(GuiFontFace(), text);
}

GAME_API
f32 GuiTextHeight()
{
	return FontTextHeight(GuiFontFace());
}


////////////////////////////////////////////////////////////////////////
// Localization

GAME_API
void SetLanguage(Language lang)
{
	LocalizationSetLanguage(GetEngine().localization, lang);
}

GAME_API
Language GetLanguage()
{
	return GetEngine().localization.language;
}

GAME_API
const char *Tr(StringId id)
{
	return LocalizedString(GetEngine().localization, id);
}


////////////////////////////////////////////////////////////////////////
// Scripts

GAME_API
const void *FindRoomScript(ID roomId, const char *scriptName)
{
	const Scene &scene = GetEngine().scene;
	const void *data = nullptr;

	const u32 scriptCount = scene.componentPools[ComponentType_Script].count;
	for (u32 i = 0; i < scriptCount && !data; ++i)
	{
		const ScriptComponent &script = scene.scriptComponents[i];
		if ( script.structIndex != NULL_SCRIPT && StrEq(script.name, scriptName) && GetEntity(script.entityId).roomId == roomId )
		{
			data = script.data;
		}
	}
	return data;
}

