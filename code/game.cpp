
constexpr f32 LOW_SCENE_WIDTH = 320;
constexpr f32 LOW_SCENE_HEIGHT = 180;

REFLEX(Script)
struct GameController
{
	REFLEX(Room)
	ID startRoom;

	REFLEX(Entity)
	ID playerId;

	float2 nextSpawnPosition;
};

enum PlayerState
{
	PlayerGrounded,
	PlayerAirborne,
	PlayerClimbing,
	PlayerCrawling,
};

REFLEX(Script)
struct PlayerController
{
	PlayerState playerState;

	REFLEX(Sprite)
	ID sprPlayerIdle;

	REFLEX(Sprite)
	ID sprPlayerRun;

	REFLEX(Sprite)
	ID sprPlayerJump;

	REFLEX(Sprite)
	ID sprPlayerFall;

	REFLEX(Sprite)
	ID sprPlayerCrawl;

	REFLEX(Sprite)
	ID sprPlayerCrawlIdle;

	REFLEX(Sprite)
	ID sprPlayerClimb;

	REFLEX(Sprite)
	ID sprPlayerClimbIdle;

	REFLEX(AudioClip)
	ID sndJump;

	float2 speed;
	f32 accel;
	f32 secondsSinceJump;
	f32 secondsSinceJumpPress;
	f32 secondsSinceGrounded;
};

REFLEX(Script)
struct CameraController
{
	REFLEX(Entity)
	ID playerId;

	Camera camera;
	f32 cameraTargetY;

	bool cutToTarget;
	float2 boundsMin;
	float2 boundsMax;
};

REFLEX(Script)
struct Teleport
{
	REFLEX(Entity)
	ID teleportId;
};

// Singletons. Also assigned every step, as a hot-reload resets them and may move script data.
static GameController *sGameController = nullptr;
#define gGameController (*sGameController)

static CameraController *sCameraController = nullptr;
#define gCameraController (*sCameraController)

REFLEX()
void Start(GameController &script)
{
	sGameController = &script;
	const ID roomId = script.startRoom ? script.startRoom : GetDefaultRoomId();
	SetRoom(roomId);
	script.nextSpawnPosition = FindSpawnPosition(roomId);
}

// The single place where game-wide changes requested during the last step are applied.
// Rooms are the engine's (SetRoom), so for now it only keeps the singleton current.
REFLEX()
void Commit(GameController &script)
{
	sGameController = &script;
}

REFLEX()
void OnRoomEnter(GameController &script)
{
	sGameController = &script;

	if ( Entity *player = TryGetEntity(script.playerId) ) {
		EntityTeleport(*player, float3{script.nextSpawnPosition.x, script.nextSpawnPosition.y, player->position.z});
	}
	if ( sCameraController ) { // Null for the first step after a hot-reload
		gCameraController.cutToTarget = true;
	}
}

REFLEX()
void OnTriggerEnter(Teleport &script)
{
	const Entity *target = TryGetEntity(script.teleportId);
	if ( target && GetOther().id == gGameController.playerId ) {
		SetRoom(target->roomId);
		gGameController.nextSpawnPosition = target->position.xy;
	}
}

// Physics constants ///////////////////////////////////////////

constexpr f32 kRunSpeed = 7.0f;
constexpr f32 kJumpSpeed = 12.0f;
constexpr f32 kGravityRise = -30.0f; // Lighter gravity while ascending so holding the button controls jump height
constexpr f32 kGravityFall = -50.0f; // ~1.8x rise: stronger gravity while falling for a snappier landing
constexpr f32 kTerminalSpeed = -25.0f; // Keeps a long fall under one tile per step so collision can't tunnel
constexpr f32 kJumpCutMultiplier = 0.35f; // Kills upward speed quickly if the button is released early
constexpr f32 kSpeedEpsilon = 0.2f;
constexpr f32 kClimbSpeed = 4.0f;
constexpr f32 kCoyoteTime = 0.1f;
constexpr f32 kCrawlSpeed = 1.0f; // Hands and knees step 6px per 6 frames of spr_playercrawl, so its fps must stay 16 * kCrawlSpeed
constexpr f32 kCrawlHeight = 0.9f; // Under 1: IsColliderInBox includes the max edge, so a box one tile tall never fits a one-tile gap

REFLEX()
void Start(PlayerController &script)
{
	script.playerState = PlayerAirborne;
	script.speed = {};
	script.accel = 50;
	script.secondsSinceJump = 99.9f;
	script.secondsSinceJumpPress = 99.9f;
	script.secondsSinceGrounded = 99.9f;
}

static bool IsOnPlatform(float2 pos, float2 size)
{
	const u32 below = GetColliderAtWorldPos(float2{pos.x + 0.5f * size.x, pos.y - 0.1f});
	// Solid support wins over a platform under the center, as it does when landing
	return (below == COLLIDER_PLATFORM || below == COLLIDER_LADDER) && !IsColliderInBox(float2{pos.x, pos.y - 0.1f}, size, COLLIDER_SOLID);
}

static bool TryGrabLadder(PlayerController &script, const GameInput &input, float2 &pos, float2 size)
{
	const f32 ladderX = pos.x + 0.5f * size.x;
	const bool ladderAtBody = GetColliderAtWorldPos(float2{ladderX, pos.y + 0.5f * size.y}) == COLLIDER_LADDER;
	const bool ladderBelow = GetColliderAtWorldPos(float2{ladderX, pos.y - 0.1f}) == COLLIDER_LADDER;

	const bool onGround = script.playerState == PlayerGrounded;
	const bool grabUp = input.action.press && input.move.y > 0.5f && ladderAtBody && script.speed.y <= 0.0f;
	const bool grabDown = input.action.press && input.move.y < -0.5f && ladderBelow && onGround;
	if (!grabUp && !grabDown) {
		return false;
	}

	// A box one cell wide touches both neighbouring columns when aligned to the grid,
	// so it sits a hair towards the free side or leaving the ladder would hit the wall.
	const f32 snapX = Floor(ladderX) + 0.5f - 0.5f * size.x;
	const bool leftBlocked = IsColliderInBox(float2{snapX - 0.01f, pos.y}, size, COLLIDER_SOLID);
	pos.x = leftBlocked ? snapX + 0.01f : snapX - 0.01f;
	script.speed = {};
	return true;
}

static void MoveHorizontal(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 maxSpeed)
{
	const f32 deltaSeconds = SIMULATE_SECONDS;
	const f32 accel = script.accel;
	float2 &speed = script.speed;

	f32 direction = input.move.x;

	// X ///////////////////////////////////////////////////////////

	if ((direction < 0.0f && speed.x > 0.0f) || (direction > 0.0f && speed.x < 0.0f) || !direction )
	{
		// Retune of the old per-frame 0.8 factor, kept identical at 60Hz but framerate independent
		constexpr f32 kFrictionAt60Hz = 0.8f;
		speed.x *= Pow(kFrictionAt60Hz, deltaSeconds * 60.0f);
	}

	speed.x = speed.x + direction * accel * deltaSeconds;

	speed.x = Clamp(speed.x, -maxSpeed, maxSpeed);

	// Only without input: the first accelerating step advances less than the epsilon,
	// so the player could never start moving.
	if ( !direction && Abs(speed.x) < kSpeedEpsilon ) { speed.x = 0.0f; }

	const f32 prevX = pos.x;
	pos.x += speed.x * deltaSeconds;

	if (IsColliderInBox(pos, size, COLLIDER_SOLID)) {
		pos.x = prevX;
		speed.x = 0.0f;
	}
}

static void MoveVertical(PlayerController &script, float2 &pos, float2 size)
{
	const f32 deltaSeconds = SIMULATE_SECONDS;
	float2 &speed = script.speed;

	// Y ///////////////////////////////////////////////////////////

	const f32 gravity2 = speed.y > 0 ? kGravityRise : kGravityFall;
	const f32 prevY = pos.y;
	pos.y += speed.y * deltaSeconds + 0.5 * gravity2 * deltaSeconds * deltaSeconds;
	speed.y = Max(speed.y + gravity2 * deltaSeconds, kTerminalSpeed);

}

static PlayerState ApplyColliders(PlayerController &script, float2 prevPos, float2 &pos, float2 size, f32 screenBottom)
{
	float2 &speed = script.speed;

	// Only landing on a surface grounds the player, hitting a ceiling does not
	PlayerState state = PlayerAirborne;
	const f32 prevY = prevPos.y;

	if (IsColliderInBox(pos, size, COLLIDER_SOLID)) {
		if (prevY < pos.y) {
			pos.y = prevY;
		} else {
			pos.y = Floor(prevY);
			state = PlayerGrounded;
		}
		speed.y = 0.0f;
	}

	if (speed.y < 0.0)
	{
		const f32 centerX = pos.x + 0.5f * size.x;
		const float2 prevVertical = {centerX, prevY};
		const u32 colliderBelow = GetColliderAtWorldPos(float2{centerX, pos.y});
		if (GetColliderAtWorldPos(prevVertical) == 0 &&
			(colliderBelow == COLLIDER_PLATFORM || colliderBelow == COLLIDER_LADDER)) {
			if (prevY > pos.y) {
				pos.y = Floor(prevY);
				speed.y = 0.0f;
				state = PlayerGrounded;
			}
		}
	}

	if (pos.y < screenBottom) {
		pos.y = screenBottom;
		speed.y = 0;
		state = PlayerGrounded;
	}

	return state;
}

static bool TryJump(PlayerController &script)
{
	return script.secondsSinceJump > 0.2f && script.secondsSinceGrounded < kCoyoteTime && script.secondsSinceJumpPress < 0.1f;
}

static PlayerState SimulateWalking(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 screenBottom)
{
	if (TryGrabLadder(script, input, pos, size)) {
		return PlayerClimbing;
	}

	if (input.move.y < -0.5f && !IsOnPlatform(pos, size)) {
		return PlayerCrawling;
	}

	script.secondsSinceGrounded = 0.0f;

	// Grounded state comes from last frame's collision resolution, before this frame moves the player
	if (TryJump(script)) {
		script.secondsSinceJump = 0.0f;
		script.secondsSinceGrounded = kCoyoteTime;
		if (input.move.y < 0.0 && Abs(input.move.y) > Abs(2 * input.move.x) && IsOnPlatform(pos, size)) {
			pos.y -= 0.1;
		} else {
			script.speed.y = kJumpSpeed;
		}
		PlayAudioClip(script.sndJump);
	}

	const float2 prevPos = pos;

	MoveHorizontal(script, input, pos, size, kRunSpeed);
	MoveVertical(script, pos, size);
	return ApplyColliders(script, prevPos, pos, size, screenBottom);
}

static PlayerState SimulateAirborne(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 screenBottom)
{
	const float2 prevPos = pos;

	if (TryGrabLadder(script, input, pos, size)) {
		return PlayerClimbing;
	}

	if (TryJump(script)) {
		script.secondsSinceJump = 0.0f;
		script.secondsSinceGrounded = kCoyoteTime;
		script.speed.y = kJumpSpeed;
		PlayAudioClip(script.sndJump);
	}

	MoveHorizontal(script, input, pos, size, kRunSpeed);

	if (script.speed.y > 0 && !input.jump.pressed) {
		script.speed.y *= kJumpCutMultiplier;
	}

	MoveVertical(script, pos, size);
	return ApplyColliders(script, prevPos, pos, size, screenBottom);
}

static PlayerState SimulateClimbing(PlayerController &script, const GameInput &input, float2 &pos, float2 size)
{
	if (input.jump.press) {
		script.speed.y = kJumpSpeed;
		PlayAudioClip(script.sndJump);
		return PlayerAirborne;
	}

	const float2 prevPos = pos;
	pos += kClimbSpeed * SIMULATE_SECONDS * input.move;

	if (IsColliderInBox(float2{pos.x, prevPos.y}, size, COLLIDER_SOLID)) {
		pos.x = prevPos.x;
	}

	const f32 centerX = pos.x + 0.5f * size.x;
	const u32 atFeet = GetColliderAtWorldPos(float2{centerX, pos.y});
	const u32 atHead = GetColliderAtWorldPos(float2{centerX, pos.y + size.y});
	const u32 atBody = GetColliderAtWorldPos(float2{centerX, pos.y + 0.5f * size.y});
	const u32 belowFeet = GetColliderAtWorldPos(float2{centerX, Floor(pos.y) - 0.5f});

	if (atFeet == COLLIDER_SOLID) {
		pos.y = Ceil(pos.y);
		return PlayerGrounded;
	}
	if (atHead == COLLIDER_SOLID) {
		pos.y = prevPos.y;
		return PlayerClimbing;
	}
	if (atFeet == COLLIDER_LADDER) {
		return PlayerClimbing;
	}
	if (belowFeet == COLLIDER_LADDER) {
		pos.y = Floor(pos.y);
		return PlayerGrounded;
	}
	return atBody == COLLIDER_LADDER ? PlayerClimbing : PlayerAirborne;
}

static PlayerState SimulateCrawling(PlayerController &script, const GameInput &input, float2 &pos, float2 standSize, float2 crawlSize, f32 screenBottom)
{
	const bool canStand = !IsColliderInBox(pos, standSize, COLLIDER_SOLID);
	if (canStand && input.move.y >= -0.5f) {
		return PlayerGrounded;
	}

	const float2 prevPos = pos;

	MoveHorizontal(script, input, pos, crawlSize, kCrawlSpeed);
	MoveVertical(script, pos, crawlSize);
	const PlayerState state = ApplyColliders(script, prevPos, pos, crawlSize, screenBottom);

	if (state == PlayerGrounded) {
		script.secondsSinceGrounded = 0.0f;
	} else if (!IsColliderInBox(pos, standSize, COLLIDER_SOLID)) {
		return PlayerAirborne;
	}
	return PlayerCrawling;
}

REFLEX()
void Simulate(PlayerController &script)
{
	const ID roomId = GetCurrentRoomId();
	const GameInput &input = GetInput();

	const f32 deltaSeconds = SIMULATE_SECONDS;

	Entity &player = GetSelf();
	SpriteComponent &sprite = GetSpriteComponent(player.id);
	const ColliderComponent &collider = GetColliderComponent(player.id);

	const Room &room = GetRoom(roomId);
	const float4 roomBounds = RoomOuterBounds(room);
	const f32 screenLeft = roomBounds.x;
	const f32 screenRight = roomBounds.z;
	const f32 screenBottom = roomBounds.y;
	const f32 screenTop = roomBounds.w;

	const float2 size = collider.size;
	const float2 crawlSize = {size.x, kCrawlHeight};
	float2 pos = player.position.xy + collider.offset;

	if (input.jump.press) {
		script.secondsSinceJumpPress = 0.0f;
	} else {
		script.secondsSinceJumpPress += deltaSeconds;
	}

	switch (script.playerState)
	{
		case PlayerGrounded: script.playerState = SimulateWalking(script, input, pos, size, screenBottom); break;
		case PlayerAirborne: script.playerState = SimulateAirborne(script, input, pos, size, screenBottom); break;
		case PlayerClimbing: script.playerState = SimulateClimbing(script, input, pos, size); break;
		case PlayerCrawling: script.playerState = SimulateCrawling(script, input, pos, size, crawlSize, screenBottom); break;
	}

	script.secondsSinceJump += deltaSeconds;
	script.secondsSinceGrounded += deltaSeconds;

	// Player bounds
	pos.x = Clamp(pos.x, screenLeft, screenRight - size.x);
	pos.y = Clamp(pos.y, screenBottom, screenTop - size.y);

	player.position.xy = pos - collider.offset;

	// Animation
	const float2 speed = script.speed;
	if ( script.playerState == PlayerClimbing )
	{
		const bool moving = input.move.x != 0.0f || input.move.y != 0.0f;
		sprite.spriteId = moving ? script.sprPlayerClimb : script.sprPlayerClimbIdle;
	}
	else if ( script.playerState == PlayerCrawling )
	{
		if ( Abs(speed.x) < kSpeedEpsilon ) {
			sprite.spriteId = script.sprPlayerCrawlIdle;
		} else {
			sprite.spriteId = script.sprPlayerCrawl;
		}
	}
	else if ( script.playerState == PlayerGrounded )
	{
		if ( Abs(speed.x) < kSpeedEpsilon ) {
			sprite.spriteId = script.sprPlayerIdle;
		} else {
			sprite.spriteId = script.sprPlayerRun;
		}
	}
	else
	{
		if ( speed.y >= 0.0f ) {
			sprite.spriteId = script.sprPlayerJump;
		} else {
			sprite.spriteId = script.sprPlayerFall;
		}
	}

	if ( speed.x > 0 ) {
		sprite.flipX = false;
	} else if ( speed.x < 0 ) {
		sprite.flipX = true;
	}
}


REFLEX()
void Start(CameraController &script)
{
	sCameraController = &script;
	const f32 fovyDeg = GAME_CAMERA_FOVY;
	const f32 zcam = GameCameraDistance();

	script.camera = {
		.projectionType = ProjectionPerspective,
		.position = {0, 0, zcam},
		.orientation = { 0, 0 },
		.znear = 1.0f,
		.zfar = 1000.0f,
		.fovy = fovyDeg,
	};

	SetCamera(script.camera);

	script.cutToTarget = true;
}

REFLEX()
void Follow(CameraController &script)
{
	sCameraController = &script;

	const ID roomId = GetCurrentRoomId();

	Entity &player = GetEntity(script.playerId);
	const float2 playerPos = player.position.xy;

	const Room &room = GetRoom(roomId);

	const f32 visHalfWidth = 0.5f * LOW_SCENE_WIDTH / ART_PIXELS_PER_METER;
	const f32 visHalfHeight = 0.5f * LOW_SCENE_HEIGHT / ART_PIXELS_PER_METER;
	const float2 visCenter = script.cutToTarget ? playerPos : script.camera.position.xy;
	const float2 visRegionMin = float2{visCenter.x - visHalfWidth, visCenter.y - visHalfHeight};
	const float2 visRegionMax = float2{visCenter.x + visHalfWidth, visCenter.y + visHalfHeight};

	constexpr f32 kLookAheadSeconds = 0.0;
	constexpr f32 kVerticalWindow = 1.5f;
	constexpr f32 kFollowAt60Hz = 0.1f;
	constexpr f32 kBoundsAt60Hz = 0.05f;
	constexpr f32 kSnapEpsilon = 1.0f / ART_PIXELS_PER_METER;

	const float4 roomBounds = RoomInnerBounds(room);
	const float2 roomMin = roomBounds.xy;
	const float2 roomMax = roomBounds.zw;

	float2 targetMin = roomMin;
	float2 targetMax = roomMax;

	const u32 regionCount = GetCameraRegionCount();
	for (u32 i = 0; i < regionCount; ++i)
	{
		const CameraRegionComponent &region = GetCameraRegion(i);
		const float2 regionMin = GetEntity(region.entityId).position.xy + region.offset;
		const float2 regionMax = regionMin + region.size;

		if (playerPos.x >= regionMin.x && playerPos.x < regionMax.x &&
			playerPos.y >= regionMin.y && playerPos.y < regionMax.y) {
		}

		const bool outsideX = playerPos.x < regionMin.x || playerPos.x >= regionMax.x;
		const bool outsideY = playerPos.y < regionMin.y || playerPos.y >= regionMax.y;
		const bool rowsVisible = visRegionMax.y > regionMin.y && visRegionMin.y < regionMax.y;
		const bool columnsVisible = visRegionMax.x > regionMin.x && visRegionMin.x < regionMax.x;

		if (outsideX && (!outsideY || rowsVisible))
		{
			if (playerPos.x < regionMin.x) {
				targetMax.x = Min(targetMax.x, regionMin.x);
			}
			if (playerPos.x >= regionMax.x) {
				targetMin.x = Max(targetMin.x, regionMax.x);
			}
		}
		else if (!outsideX || columnsVisible)
		{
			if (playerPos.y < regionMin.y) {
				targetMax.y = Min(targetMax.y, regionMin.y);
			}
			if (playerPos.y >= regionMax.y) {
				targetMin.y = Max(targetMin.y, regionMax.y);
			}
		}
	}

	targetMin = Max(targetMin, roomMin);
	targetMax = Min(targetMax, roomMax);

	if (script.cutToTarget) {
		script.boundsMin = targetMin;
		script.boundsMax = targetMax;
	} else {
		const f32 boundsT = 1.0f - Pow(1.0f - kBoundsAt60Hz, SIMULATE_SECONDS * 60.0f);
		script.boundsMin = Lerp(script.boundsMin, targetMin, boundsT);
		script.boundsMax = Lerp(script.boundsMax, targetMax, boundsT);
		if (Length(targetMin - script.boundsMin) < kSnapEpsilon) {
			script.boundsMin = targetMin;
		}
		if (Length(targetMax - script.boundsMax) < kSnapEpsilon) {
			script.boundsMax = targetMax;
		}
	}

	const float2 halfSceneSize = 0.5f * float2{LOW_SCENE_WIDTH, LOW_SCENE_HEIGHT} / ART_PIXELS_PER_METER;
	f32 cameraLeft = script.boundsMin.x + halfSceneSize.x;
	f32 cameraRight = script.boundsMax.x - halfSceneSize.x;
	f32 cameraBottom = script.boundsMin.y + halfSceneSize.y;
	f32 cameraTop = script.boundsMax.y - halfSceneSize.y;

	if (cameraLeft > cameraRight) {
		cameraLeft = cameraRight = 0.5f * (script.boundsMin.x + script.boundsMax.x);
	}
	if (cameraBottom > cameraTop) {
		cameraBottom = cameraTop = 0.5f * (script.boundsMin.y + script.boundsMax.y);
	}

	script.cameraTargetY = Clamp(script.cameraTargetY, playerPos.y - kVerticalWindow, playerPos.y + kVerticalWindow);

	// Camera easing / interpolation
	const float2 target = { playerPos.x, script.cameraTargetY };
	const f32 t = 1.0f - Pow(1.0f - kFollowAt60Hz, SIMULATE_SECONDS * 60.0f);
	const float2 prevCameraPos = script.camera.position.xy;
	float2 cameraPos = Lerp(prevCameraPos, target, t);
	if (Length(target - cameraPos) < kSnapEpsilon) {
		cameraPos = target;
	}

	// Cancel easing
	if ( script.cutToTarget ) {
		cameraPos = target;
	}

	script.camera.position.x = Clamp(cameraPos.x, cameraLeft, cameraRight);
	script.camera.position.y = Clamp(cameraPos.y, cameraBottom, cameraTop);

	// The renderer rounds the camera and the player to pixels independently, so a
	// fractional distance between them shows as a 1px wobble of whichever is being
	// watched. Per axis: while the camera travels with the player, the submitted camera
	// sits a whole number of pixels from it, so the player holds its screen pixel;
	// while the player moves across a slower camera it is left alone, or the whole
	// scene would shake instead. script.camera stays unsnapped so the lerp never stalls.
	Camera camera = script.camera;
	const f32 pixelSize = 1.0f / GetScenePixelsPerMeter();
	const float2 cameraStep = script.camera.position.xy - prevCameraPos;
	const float2 offsetStep = cameraStep - (playerPos - player.prevPosition.xy);
	const float2 offset = script.camera.position.xy - playerPos;
	if (Abs(offsetStep.x) < Abs(cameraStep.x)) {
		camera.position.x = playerPos.x + Round(offset.x / pixelSize) * pixelSize;
	}
	if (Abs(offsetStep.y) < Abs(cameraStep.y)) {
		camera.position.y = playerPos.y + Round(offset.y / pixelSize) * pixelSize;
	}

	SetCamera(camera);

	script.cutToTarget = false;
}
