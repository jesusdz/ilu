#include "ids.generated.h"

const char *const GameTitle = "ilu";

constexpr Transition kSlowTransition = {
	.type = Transition_Fade,
	.outSeconds = 2.0f,
	.coveredSeconds = 0.5f,
	.inSeconds = 2.0f,
};

constexpr Transition kDoorTransition = {
	.type = Transition_Fade,
	.outSeconds = 0.2f,
	.inSeconds = 0.2f,
};

constexpr Transition kPauseTransition = {
	.type = Transition_Fade,
	.outSeconds = 0.1f,
	.inSeconds = 0.1f,
	.coveredMusicVolume = 0.3f,
	.musicVolume = 0.3f,
};

constexpr Transition kResumeTransition = {
	.type = Transition_Fade,
	.outSeconds = 0.1f,
	.inSeconds = 0.1f,
	.coveredMusicVolume = 0.3f,
	.musicVolume = 1.0f,
};

REFLEX()
enum GameMode
{
	GameMode_Playing,
	GameMode_Menu,
	GameMode_Paused,
};

REFLEX()
enum Area
{
	Area_None,
	Area_MainMenu,
	Area_Forest,
};

REFLEX(Script)
struct RoomInfo
{
	REFLEX()
	GameMode mode;

	REFLEX()
	Area area;
};

REFLEX(Count)
enum Milestone
{
	Milestone_None,
	Milestone_ForestKeyTaken,
	Milestone_ForestDoorOpen,
	Milestone_Count,
};

REFLEX(Count)
enum Item
{
	Item_None,
	Item_ForestKey,
	Item_Count,
};

REFLEX(Script)
struct Pickup
{
	REFLEX()
	Item item;

	REFLEX()
	Milestone milestone;
};

REFLEX(Script)
struct LockedDoor
{
	REFLEX()
	Item key;

	REFLEX()
	Milestone milestone;

	ID doorId;
};

struct MenuNavigation
{
	i32 selectedItem;
	f32 prevMoveY;
};

struct Progress
{
	u64 milestones;
	u64 items;
	ID roomId;
	float2 spawnPosition;
};

REFLEX(Script)
struct GameController
{
	ID playerId;

	bool didEnterRoom;
	float2 nextSpawnPosition;
	GameMode mode;
	ID music;
	MenuNavigation menuNavigation;
	Progress progress;
	bool hasSave;

	bool highlightedItems[Item_Count];
	Item usedItemRequest;
	Item usedItem;
};

REFLEX(Script)
struct MainMenu
{
};

REFLEX(Script)
struct PauseMenu
{
};

REFLEX(Script)
struct CameraController
{
	Camera camera;
	f32 cameraTargetY;

	bool cutToTarget;
	float2 boundsMin;
	float2 boundsMax;
};

enum PlayerState
{
	PlayerGrounded,
	PlayerAirborne,
	PlayerClimbing,
	PlayerCrawling,
	PlayerCrouching,
	PlayerStandingUp,
	PlayerSwinging,
};

REFLEX(Script)
struct PlayerController
{
	PlayerState playerState;

	float2 speed;
	f32 accel;
	f32 secondsSinceJump;
	f32 secondsSinceJumpPress;
	f32 secondsSinceGrounded;
	f32 secondsCrouching;
	f32 secondsStandingUp;

	ID ropeId;
	f32 ropeDistance;
};

REFLEX(Script)
struct Teleport
{
	REFLEX(Entity)
	ID teleportId;
};

// Singletons. Assigned in Register, which also runs after a hot-reload resets them and may move script data.
static GameController *sGameController = nullptr;
static CameraController *sCameraController = nullptr;
#define gGameController (*sGameController)
#define gCameraController (*sCameraController)

REFLEX()
void Register(GameController &script) { sGameController = &script; }
REFLEX()
void Register(CameraController &script) { sCameraController = &script; }


////////////////////////////////////////////////////////////////////////
// Areas

struct AreaInfo
{
	ID music;
};

static AreaInfo GetAreaInfo(Area area)
{
	AreaInfo info = {};
	switch ( area )
	{
		case Area_None:
			break;
		case Area_MainMenu:
			info.music = ID_Music_main_menu;
			break;
		case Area_Forest:
			info.music = ID_Music_rain_on_old_leaves;
			break;
	}
	return info;
}


////////////////////////////////////////////////////////////////////////
// Progress persistency

struct SaveKey
{
	u32 value;
	u32 key;
};

// Keys are just random numbers, never change any existing key, and for new elements, make up a new key
constexpr SaveKey kMilestoneKeys[] = {
	{ Milestone_ForestKeyTaken, 0x8C41F2A7 },
	{ Milestone_ForestDoorOpen, 0x3E95B06D },
};

constexpr SaveKey kItemKeys[] = {
	{ Item_ForestKey, 0x5BD7190E },
};

constexpr ID kItemSprites[] = {
	NullID, // Item_None
	ID_Sprite_item_key,
};

CT_ASSERT(ARRAY_COUNT(kMilestoneKeys) == Milestone_Count - 1); // All but Milestone_None
CT_ASSERT(ARRAY_COUNT(kItemKeys) == Item_Count - 1); // All but Item_None
CT_ASSERT(ARRAY_COUNT(kItemSprites) == Item_Count);

constexpr const char *kSaveFilename = "savegame.bin";
constexpr u32 kSaveMagic = 0x53554C49; // "ILUS"
constexpr u32 kSaveVersion = 1;

struct SaveFile
{
	u32 magic;
	u32 version;
	ID roomId;
	float2 spawnPosition;
	u32 milestoneCount;
	u32 itemCount;
	u32 milestoneKeys[64];
	u32 itemKeys[64];
};

static u32 SaveBits(u64 inputBits, const SaveKey keys[], u32 outputKeys[], u32 keyCount)
{
	u32 count = 0;
	for (u32 i = 0; i < keyCount; ++i)
	{
		if ( inputBits & (1ull << keys[i].value) ) {
			outputKeys[count++] = keys[i].key;
		}
	}
	return count;
}

static u64 LoadBits(const u32 savedKeys[], u32 savedCount, const SaveKey keys[], u32 keyCount)
{
	u64 bits = 0;
	for (u32 s = 0; s < savedCount; ++s)
	{
		bool found = false;
		for (u32 i = 0; i < keyCount; ++i)
		{
			if ( keys[i].key == savedKeys[s] )
			{
				bits |= 1ull << keys[i].value;
				found = true;
			}
		}
		if ( !found )
		{
			LOG(Warning, "Saved game: unknown key 0x%x, it is ignored.\n", savedKeys[s]);
		}
	}
	return bits;
}

static void SaveProgress(const Progress &progress)
{
	SaveFile file = {
		.magic = kSaveMagic,
		.version = kSaveVersion,
		.roomId = progress.roomId,
		.spawnPosition = progress.spawnPosition,
	};
	file.milestoneCount = SaveBits(progress.milestones, kMilestoneKeys, file.milestoneKeys, ARRAY_COUNT(kMilestoneKeys));
	file.itemCount = SaveBits(progress.items, kItemKeys, file.itemKeys, ARRAY_COUNT(kItemKeys));

	const FilePath path = MakePath(DataDir, kSaveFilename);
	if ( WriteEntireFile(path.str, &file, sizeof(file)) ) {
		gGameController.hasSave = true;
	} else {
		LOG(Warning, "Saved game: could not write %s.\n", path.str);
	}
}

static bool LoadProgress(Progress &progress)
{
	const FilePath path = MakePath(DataDir, kSaveFilename);

	bool ok = false;
	u64 size = 0;
	if ( GetFileSize(path.str, size, false) )
	{
		SaveFile file = {};
		if ( size == sizeof(file) && ReadEntireFile(path.str, &file, sizeof(file)) ) {
			ok = file.magic == kSaveMagic && file.version == kSaveVersion;
		}

		if ( ok )
		{
			progress.milestones = LoadBits(file.milestoneKeys, Min(file.milestoneCount, 64u), kMilestoneKeys, ARRAY_COUNT(kMilestoneKeys));
			progress.items = LoadBits(file.itemKeys, Min(file.itemCount, 64u), kItemKeys, ARRAY_COUNT(kItemKeys));
			progress.roomId = file.roomId;
			progress.spawnPosition = file.spawnPosition;
		}
		else
		{
			LOG(Warning, "Saved game: %s is not a valid save, it is ignored.\n", path.str);
		}
	}
	return ok;
}


////////////////////////////////////////////////////////////////////////
// Progress runtime

static bool HasMilestone(Milestone milestone)
{
	return ( gGameController.progress.milestones & (1ull << milestone) ) != 0;
}

static void SetMilestone(Milestone milestone)
{
	gGameController.progress.milestones |= 1ull << milestone;
}

static bool HasItem(Item item)
{
	return ( gGameController.progress.items & (1ull << item) ) != 0;
}

static void AddItem(Item item)
{
	gGameController.progress.items |= 1ull << item;
}

static void RemoveItem(Item item)
{
	gGameController.progress.items &= ~(1ull << item);
}

static void HighlightItem(Item item)
{
	gGameController.highlightedItems[item] = true;
}

static bool IsItemHighlighted(Item item)
{
	const bool res = gGameController.highlightedItems[item];
	return res;
}

static void UseItem(Item item)
{
	gGameController.usedItemRequest = item;
}

static bool ItemWasUsed(Item item)
{
	const bool res = gGameController.usedItem == item;
	return res;
}


////////////////////////////////////////////////////////////////////////
// Utils

static RoomInfo FindRoomInfo(ID roomId)
{
	const RoomInfo *roomInfo = (const RoomInfo*)FindRoomScript(roomId, "RoomInfo");
	return roomInfo ? *roomInfo : RoomInfo{};
}

static Transition WithMusicFade(ID roomId, Transition transition)
{
	const AreaInfo areaInfo = GetAreaInfo(FindRoomInfo(roomId).area);
	const bool musicChanges = areaInfo.music && areaInfo.music != gGameController.music;
	transition.coveredMusicVolume = musicChanges ? 0.0f : 1.0f;
	transition.musicVolume = 1.0f;
	return transition;
}

static void GoToRoom(ID roomId, float2 spawnPosition, const Transition &transition)
{
	SetRoom(roomId, WithMusicFade(roomId, transition));
	gGameController.nextSpawnPosition = spawnPosition;
}


////////////////////////////////////////////////////////////////////////
// Scripts

REFLEX()
void Start(GameController &controller)
{
	const ID roomId = GetDefaultRoomId();
	controller.nextSpawnPosition = FindSpawnPosition(roomId);
	controller.music = NullID;

	controller.progress = {};
	controller.hasSave = LoadProgress(controller.progress);
}

REFLEX()
void Stop(GameController &controller)
{
	RemoveEntity(controller.playerId);
}

REFLEX()
void OnRoomEnter(GameController &controller)
{
	controller.didEnterRoom = true;

	controller.menuNavigation.selectedItem = 0;
	controller.menuNavigation.prevMoveY = GetGuiInput().move.y;
}

REFLEX()
void Simulate(GameController &controller)
{
	if ( controller.mode == GameMode_Playing && GetInput().menu.press ) {
		PushRoom(ID_Room_pause_menu, kPauseTransition);
	}
}

REFLEX()
void Commit(GameController &controller)
{
	const RoomInfo roomInfo = FindRoomInfo(GetCurrentRoomId());
	controller.mode = roomInfo.mode;

	for ( u32 i = 0; i < Item_Count; ++i ) {
		controller.highlightedItems[i] = false;
	}
	controller.usedItem = controller.usedItemRequest;
	controller.usedItemRequest = Item_None;

	ShowFog(controller.mode == GameMode_Playing);

	if ( controller.didEnterRoom )
	{
		if ( controller.mode == GameMode_Playing )
		{
			Entity *player = TryGetEntity(controller.playerId);
			if ( player ) {
				EntityTeleport(*player, float3{controller.nextSpawnPosition.x, controller.nextSpawnPosition.y, player->position.z});
			} else {
				controller.playerId = InstantiatePrefab(ID_Prefab_player, Float3(controller.nextSpawnPosition, 0.0f));
			}

			controller.progress.roomId = GetCurrentRoomId();
			controller.progress.spawnPosition = controller.nextSpawnPosition;
			SaveProgress(gGameController.progress);
		}
		else if ( controller.mode == GameMode_Menu )
		{
			RemoveEntity(controller.playerId);
		}

		const AreaInfo areaInfo = GetAreaInfo(roomInfo.area);
		if ( areaInfo.music && areaInfo.music != controller.music )
		{
			controller.music = areaInfo.music;
			PlayMusic(controller.music);
		}

		gCameraController.cutToTarget = true;

		controller.didEnterRoom = false;
	}
}

static void DrawGuiInventory()
{
	constexpr float2 kInventoryPos = {10.0f, 10.0f};
	constexpr f32 kInventorySpacing = 20.0f;
	constexpr u32 frame = 0;
	constexpr float4 colorEnabled = {1, 1, 1, 1};
	constexpr float4 colorDisabled = {0.2, 0.2, 0.2, 1};

	constexpr float2 size = {16, 16};
	float2 pos = kInventoryPos;
	bool actionTaken = false; // The action button uses the first enabled item

	for ( u32 i = Item_None + 1; i < Item_Count; ++i )
	{
		const Item item = (Item)i;
		if ( HasItem(item) )
		{
			const bool enabled = IsItemHighlighted(item);
			if ( enabled )
			{
				const GuiButtonState button = GuiButton(&kItemSprites[item], pos, size);
				const bool actionPressed = !actionTaken && GetGuiInput().action.press;
				actionTaken = true;
				if ( button.clicked || actionPressed ) {
					UseItem(item);
				}
			}

			const float4 color = enabled ? colorEnabled : colorDisabled;
			GuiSprite(ID_Sprite_item_panel, pos, Gui_TopLeft, frame, color);
			GuiSprite(kItemSprites[item], pos, Gui_TopLeft, frame, color);
			pos.x += kInventorySpacing;
		}
	}
}

REFLEX()
void DrawGui(GameController &controller)
{
	if ( controller.mode == GameMode_Playing )
	{
		DrawGuiInventory();
	}
}

REFLEX()
void OnTriggerEnter(Teleport &t)
{
	const Entity *target = TryGetEntity(t.teleportId);
	if ( target && GetOther().id == gGameController.playerId ) {
		GoToRoom(target->roomId, target->position.xy, kDoorTransition);
	}
}

// Physics constants ///////////////////////////////////////////

constexpr f32 kRunSpeed = 7.0f;
constexpr f32 kClimbSpeed = 1.0f;
constexpr f32 kJumpSpeed = 12.0f;
constexpr f32 kJumpCutMultiplier = 0.35f;
constexpr f32 kJumpCoyoteSeconds = 0.1f;
constexpr f32 kJumpBufferSeconds = 0.1f;
constexpr f32 kJumpCooldownSeconds = 0.2f;
constexpr f32 kCrawlSpeed = 1.0f;
constexpr f32 kCrawlHeight = 0.9f;
constexpr f32 kCrouchSeconds = 0.2f;
constexpr f32 kStandUpSeconds = 0.2f;
constexpr f32 kSwingAccel = 15.0f;
constexpr f32 kPlayerRopeInvMass = 0.01f;
constexpr f32 kRopeClimbSpeed = 1.5f;
constexpr f32 kGroundOverSpeedDragAt60Hz = 0.8f;
constexpr f32 kAirOverSpeedDragAt60Hz = 0.97f;
constexpr f32 kGravityRise = -30.0f;
constexpr f32 kGravityFall = -50.0f;
constexpr f32 kTerminalSpeed = -25.0f;
constexpr f32 kSpeedEpsilon = 0.2f;
constexpr f32 kMoveDownOffset = 0.5f;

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

static void MoveWithoutInterpolation(float2 &pos, float2 offset)
{
	pos += offset;
	Entity &self = GetSelf();
	self.prevPosition.x += offset.x;
	self.prevPosition.y += offset.y;
}

static bool IsOnPlatform(float2 pos, float2 size)
{
	const u32 below = GetColliderAtWorldPos(float2{pos.x + 0.5f * size.x, pos.y - 0.1f});
	// Solid support wins over a platform under the center, as it does when landing
	return (below == COLLIDER_PLATFORM || below == COLLIDER_LADDER) && !IsColliderInBox(float2{pos.x, pos.y - 0.1f}, size, COLLIDER_SOLID);
}

static bool TryGrabRope(PlayerController &script, const GameInput &input, float2 pos, float2 size)
{
	if (!input.jump.press) {
		return false;
	}

	const float2 bodyPos = pos + 0.5f * size;
	const f32 radius = 0.5f;
	if (!FindRopePoint(bodyPos, radius, script.ropeId, script.ropeDistance)) {
		return false;
	}

	const float2 ropeVelocity = GetRopeVelocity(script.ropeId, script.ropeDistance);
	HoldRope(script.ropeId, script.ropeDistance, kPlayerRopeInvMass, (script.speed - ropeVelocity) / GetDeltaSeconds());

	script.speed = {};
	return true;
}

static bool TryGrabLadder(PlayerController &script, const GameInput &input, float2 pos, float2 size)
{
	const f32 ladderX = pos.x + 0.5f * size.x;
	const bool ladderAtBody = GetColliderAtWorldPos(float2{ladderX, pos.y + 0.5f * size.y}) == COLLIDER_LADDER;

	const bool grab = input.jump.press && ladderAtBody;
	if (!grab) {
		return false;
	}

	script.speed = {};
	return true;
}

static bool TryJump(PlayerController &script)
{
	const bool willJump = script.secondsSinceJump > kJumpCooldownSeconds && script.secondsSinceGrounded < kJumpCoyoteSeconds && script.secondsSinceJumpPress < kJumpBufferSeconds;
	if ( willJump ) {
		script.secondsSinceJumpPress = kJumpBufferSeconds;
	}
	return willJump;
}

static void StartJump(PlayerController &script)
{
	script.secondsSinceJump = 0.0f;
	script.secondsSinceGrounded = kJumpCoyoteSeconds;
	script.speed.y = kJumpSpeed;
	PlaySound(ID_Sound_player_jump);
}

static bool TryDropThrough(PlayerController &script, float2 &pos, float2 crawlSize, bool canStand, PlayerState &nextState)
{
	if (!TryJump(script) || !IsOnPlatform(pos, crawlSize)) {
		return false;
	}

	const u32 below = GetColliderAtWorldPos(float2{pos.x + 0.5f * crawlSize.x, pos.y - 0.1f});
	if (below == COLLIDER_LADDER) {
		if (!canStand) {
			return false;
		}
		script.speed = {};
		MoveWithoutInterpolation(pos, float2{0.0f, -kMoveDownOffset});
		nextState = PlayerClimbing;
		return true;
	}

	MoveWithoutInterpolation(pos, float2{0.0f, -kMoveDownOffset});
	script.secondsSinceGrounded = kJumpCoyoteSeconds;
	nextState = PlayerAirborne;
	return true;
}

static void MoveHorizontal(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 maxSpeed, f32 overSpeedDragAt60Hz)
{
	const f32 deltaSeconds = SIMULATE_SECONDS;
	const f32 accel = script.accel;
	float2 &speed = script.speed;

	f32 direction = input.move.x;

	// X ///////////////////////////////////////////////////////////

	if (Abs(speed.x) > maxSpeed)
	{
		f32 excess = (Abs(speed.x) - maxSpeed) * Pow(overSpeedDragAt60Hz, deltaSeconds * 60.0f);
		if ( excess < kSpeedEpsilon ) { excess = 0.0f; }
		speed.x = (speed.x > 0.0f ? 1.0f : -1.0f) * (maxSpeed + excess);
	}
	else if ((direction < 0.0f && speed.x > 0.0f) || (direction > 0.0f && speed.x < 0.0f) || !direction )
	{
		// Retune of the old per-frame 0.8 factor, kept identical at 60Hz but framerate independent
		constexpr f32 kFrictionAt60Hz = 0.8f;
		speed.x *= Pow(kFrictionAt60Hz, deltaSeconds * 60.0f);
	}

	const f32 speedLimit = Max(maxSpeed, Abs(speed.x));
	speed.x = speed.x + direction * accel * deltaSeconds;

	speed.x = Clamp(speed.x, -speedLimit, speedLimit);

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
	pos.y += speed.y * deltaSeconds + 0.5 * gravity2 * deltaSeconds * deltaSeconds;
	speed.y = Max(speed.y + gravity2 * deltaSeconds, kTerminalSpeed);

}

struct Contacts
{
	bool ground;
	bool ceiling;
};

static Contacts ApplyColliders(PlayerController &script, float2 prevPos, float2 &pos, float2 size, f32 screenBottom)
{
	float2 &speed = script.speed;

	// Only landing on a surface grounds the player, hitting a ceiling does not
	Contacts contacts = {};
	const f32 prevY = prevPos.y;

	if (IsColliderInBox(pos, size, COLLIDER_SOLID)) {
		if (prevY < pos.y) {
			pos.y = prevY;
			contacts.ceiling = true;
		} else {
			f32 landingY = Floor(prevY);
			f32 top = 0.0f;
			if (FindSolidEntityTop(pos, size, top) && top <= prevY) {
				landingY = Max(landingY, top);
			}
			pos.y = landingY;
			contacts.ground = true;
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
				contacts.ground = true;
			}
		}
	}

	if (pos.y < screenBottom) {
		pos.y = screenBottom;
		speed.y = 0;
		contacts.ground = true;
	}

	return contacts;
}

static PlayerState SimulateWalking(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 screenBottom)
{
	script.secondsSinceGrounded = 0.0f;

	if (input.move.y > 0.5f && TryGrabLadder(script, input, pos, size)) {
		return PlayerClimbing;
	}

	if (input.move.y < -0.5f) {
		script.secondsCrouching = 0.0f;
		script.speed.x = 0.0f;
		return PlayerCrouching;
	}

	// Grounded state comes from last frame's collision resolution, before this frame moves the player
	if (TryJump(script)) {
		StartJump(script);
	}

	const float2 prevPos = pos;

	MoveHorizontal(script, input, pos, size, kRunSpeed, kGroundOverSpeedDragAt60Hz);
	MoveVertical(script, pos, size);
	const Contacts contacts = ApplyColliders(script, prevPos, pos, size, screenBottom);
	return contacts.ground ? PlayerGrounded : PlayerAirborne;
}

static PlayerState SimulateAirborne(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 screenBottom)
{
	const float2 prevPos = pos;

	if (TryGrabRope(script, input, pos, size)) {
		return PlayerSwinging;
	}

	if (TryGrabLadder(script, input, pos, size)) {
		return PlayerClimbing;
	}

	// Coyote jump
	if (TryJump(script)) {
		StartJump(script);
	}

	MoveHorizontal(script, input, pos, size, kRunSpeed, kAirOverSpeedDragAt60Hz);

	if (script.speed.y > 0 && !input.jump.pressed) {
		script.speed.y *= kJumpCutMultiplier;
	}

	MoveVertical(script, pos, size);
	const Contacts contacts = ApplyColliders(script, prevPos, pos, size, screenBottom);

	if (contacts.ground) {
		PlaySound(ID_Sound_player_land);
	}

	return contacts.ground ? PlayerGrounded : PlayerAirborne;
}

static PlayerState SimulateClimbing(PlayerController &script, const GameInput &input, float2 &pos, float2 size)
{
	if (input.jump.press && input.move.y < -0.5f) {
		script.secondsSinceJumpPress = kJumpBufferSeconds;
		script.secondsSinceGrounded = kJumpCoyoteSeconds;
		return PlayerAirborne;
	}

	if (input.jump.press) {
		StartJump(script);
		return PlayerAirborne;
	}

	const float2 prevPos = pos;
	pos += kClimbSpeed * SIMULATE_SECONDS * input.move;

	if (IsColliderInBox(float2{pos.x, prevPos.y}, size, COLLIDER_SOLID)) {
		pos.x = prevPos.x;
	}

	const f32 centerX = pos.x + 0.5f * size.x;
	const u32 atHead = GetColliderAtWorldPos(float2{centerX, pos.y + size.y});
	const u32 atBody = GetColliderAtWorldPos(float2{centerX, pos.y + 0.5f * size.y});
	const u32 atFeet = GetColliderAtWorldPos(float2{centerX, pos.y});
	//const u32 underFeet = GetColliderAtWorldPos(float2{centerX, pos.y});
	const bool climbingUp = pos.y > prevPos.y;

	if (atHead == COLLIDER_SOLID) {
		pos.y = prevPos.y;
	}
	if (atFeet == COLLIDER_SOLID) {
		pos.y = Ceil(pos.y);
		return PlayerGrounded;
	}
	if (atFeet == COLLIDER_LADDER) {
		if (atBody != COLLIDER_LADDER && climbingUp) {
			pos.y = Ceil(pos.y);
			return PlayerGrounded;
		}
		return PlayerClimbing;
	}
	return atBody == COLLIDER_LADDER ? PlayerClimbing : PlayerAirborne;
}

static PlayerState SimulateCrawling(PlayerController &script, const GameInput &input, float2 &pos, float2 standSize, float2 crawlSize, f32 screenBottom)
{
	script.secondsSinceGrounded = 0.0f;

	const bool canStand = !IsColliderInBox(pos, standSize, COLLIDER_SOLID);
	if (canStand && input.move.y >= -0.5f) {
		script.secondsStandingUp = 0.0f;
		return PlayerStandingUp;
	}

	PlayerState dropState;
	if (TryDropThrough(script, pos, crawlSize, canStand, dropState)) {
		return dropState;
	}

	const float2 prevPos = pos;

	MoveHorizontal(script, input, pos, crawlSize, kCrawlSpeed, kGroundOverSpeedDragAt60Hz);
	MoveVertical(script, pos, crawlSize);
	const Contacts contacts = ApplyColliders(script, prevPos, pos, crawlSize, screenBottom);
	if (!contacts.ground && !IsColliderInBox(pos, standSize, COLLIDER_SOLID)) {
		return PlayerAirborne;
	}
	return PlayerCrawling;
}

static PlayerState SimulateCrouching(PlayerController &script, const GameInput &input, float2 &pos, float2 standSize, float2 crawlSize, f32 screenBottom)
{
	script.secondsSinceGrounded = 0.0f;
	script.secondsCrouching += SIMULATE_SECONDS;

	const bool canStand = !IsColliderInBox(pos, standSize, COLLIDER_SOLID);
	if (canStand && input.move.y >= -0.5f) {
		script.secondsStandingUp = 0.0f;
		return PlayerStandingUp;
	}

	PlayerState dropState;
	if (TryDropThrough(script, pos, crawlSize, canStand, dropState)) {
		return dropState;
	}

	const float2 prevPos = pos;
	MoveVertical(script, pos, crawlSize);
	if (!ApplyColliders(script, prevPos, pos, crawlSize, screenBottom).ground) {
		return IsColliderInBox(pos, standSize, COLLIDER_SOLID) ? PlayerCrawling : PlayerAirborne;
	}

	const PlayerState state = (script.secondsCrouching > kCrouchSeconds && Abs(input.move.x) > 0.5) ? PlayerCrawling : PlayerCrouching;
	return state;
}

static PlayerState SimulateStandingUp(PlayerController &script, const GameInput &input, float2 &pos, float2 size, f32 screenBottom)
{
	GameInput still = input;
	still.move.x = 0.0f;
	const PlayerState state = SimulateWalking(script, still, pos, size, screenBottom);

	script.secondsStandingUp += SIMULATE_SECONDS;
	if (state == PlayerGrounded && script.secondsStandingUp < kStandUpSeconds) {
		return PlayerStandingUp;
	}
	return state;
}

static PlayerState SimulateSwinging(PlayerController &script, const GameInput &input, float2 &pos, float2 size)
{
	const Entity *rope = TryGetEntity(script.ropeId);
	if (!rope || rope->activity != Activity_Active) {
		return PlayerAirborne;
	}

	const float2 ropeVelocity = GetRopeVelocity(script.ropeId, script.ropeDistance);

	if (input.jump.press && input.move.y < -0.5f) {
		script.secondsSinceJumpPress = kJumpBufferSeconds;
		script.secondsSinceGrounded = kJumpCoyoteSeconds;
		script.speed = ropeVelocity;
		return PlayerAirborne;
	}

	if (input.jump.press) {
		StartJump(script);
		script.speed.x = ropeVelocity.x;
		script.speed.y = Max(ropeVelocity.y, kJumpSpeed);
		return PlayerAirborne;
	}

	const f32 climb = -input.move.y * kRopeClimbSpeed * GetDeltaSeconds();
	script.ropeDistance = Clamp(script.ropeDistance + climb, GetRopeSegmentLength(script.ropeId), GetRopeLength(script.ropeId));

	HoldRope(script.ropeId, script.ropeDistance, kPlayerRopeInvMass, float2{input.move.x * kSwingAccel, 0.0f});

	pos = GetRopePoint(script.ropeId, script.ropeDistance) - 0.5f * size;

	return PlayerSwinging;
}

REFLEX()
void Simulate(PlayerController &script)
{
	if ( gGameController.mode != GameMode_Playing || IsTransitioning() ) {
		return;
	}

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

	// Jump buffer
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
		case PlayerCrouching: script.playerState = SimulateCrouching(script, input, pos, size, crawlSize, screenBottom); break;
		case PlayerStandingUp: script.playerState = SimulateStandingUp(script, input, pos, size, screenBottom); break;
		case PlayerSwinging: script.playerState = SimulateSwinging(script, input, pos, size); break;
	}

	script.secondsSinceJump += deltaSeconds;
	script.secondsSinceGrounded += deltaSeconds;

	// Player bounds
	pos.x = Clamp(pos.x, screenLeft, screenRight - size.x);
	pos.y = Clamp(pos.y, screenBottom, screenTop - size.y);

	player.position.xy = pos - collider.offset;

	// Animation
	const float2 speed = script.speed;
	sprite.animPaused = false;
	if ( script.playerState == PlayerClimbing || script.playerState == PlayerSwinging )
	{
		const bool moving = input.move.x != 0.0f || input.move.y != 0.0f;
		sprite.spriteId = ID_Sprite_player_climb;
		sprite.animPaused = !moving;
	}
	else if ( script.playerState == PlayerCrawling )
	{
		sprite.spriteId = ID_Sprite_player_crawl;
		sprite.animPaused = Abs(speed.x) < kSpeedEpsilon;
	}
	else if ( script.playerState == PlayerCrouching )
	{
		sprite.spriteId = ID_Sprite_player_crouch;
	}
	else if ( script.playerState == PlayerStandingUp )
	{
		sprite.spriteId = ID_Sprite_player_stand_up;
	}
	else if ( script.playerState == PlayerGrounded )
	{
		if ( Abs(speed.x) < kSpeedEpsilon ) {
			sprite.spriteId = ID_Sprite_player_idle;
		} else {
			sprite.spriteId = ID_Sprite_player_run;
		}
	}
	else
	{
		if ( speed.y > 0.0f ) {
			sprite.spriteId = ID_Sprite_player_jump;
		} else {
			sprite.spriteId = ID_Sprite_player_fall;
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
}

REFLEX()
void Follow(CameraController &script)
{
	const Room &room = GetRoom();

	const Entity *playerPtr = TryGetEntity(gGameController.playerId);
	const bool playing = gGameController.mode == GameMode_Playing;
	if ( !playerPtr || !playing )
	{
		const float4 roomBounds = RoomInnerBounds(room);
		script.camera.position.xy = 0.5f * (roomBounds.xy + roomBounds.zw);
		SetCamera(script.camera);
		script.cutToTarget = true; // Back from a pushed room, the camera jumps to the player instead of gliding across the world
		return;
	}
	const Entity &player = *playerPtr;
	const float2 playerPos = player.position.xy;

	const float2 halfSceneSize = 0.5f * float2{(f32)ART_WIDTH, (f32)ART_HEIGHT} / ART_PIXELS_PER_METER;
	const float2 visCenter = script.cutToTarget ? playerPos : script.camera.position.xy;
	const float2 visRegionMin = visCenter - halfSceneSize;
	const float2 visRegionMax = visCenter + halfSceneSize;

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

static void StartNewGame()
{
	const ID roomId = ID_Room_forest_01;
	gGameController.progress = {};
	GoToRoom(roomId, FindSpawnPosition(roomId), kSlowTransition);
}

static void ChangeLanguage()
{
	Language lang = GetLanguage();
	lang = (Language)( ( lang + 1 ) % LanguageCount );
	SetLanguage(lang);
}

static void NavigateMenu(MenuNavigation &navigation, u32 itemCount)
{
	const GameInput &input = GetGuiInput();

	const bool up   = input.move.y >  0.5f && navigation.prevMoveY <=  0.5f;
	const bool down = input.move.y < -0.5f && navigation.prevMoveY >= -0.5f;
	navigation.prevMoveY = input.move.y;

	const u32 prevSelectedItem = navigation.selectedItem;
	navigation.selectedItem = Clamp(navigation.selectedItem + (down ? 1 : 0) - (up ? 1 : 0), 0, (i32)itemCount - 1);

	if (prevSelectedItem != navigation.selectedItem) {
		PlaySound(ID_Sound_menu_move);
	}
}

static void ResumeGame()
{
	PopRoom(kResumeTransition);
}

static void QuitToMainMenu()
{
	const ID roomId = GetDefaultRoomId();
	ResetRoomStack(roomId, WithMusicFade(roomId, kSlowTransition));
}

static void ContinueGame()
{
	const Progress &progress = gGameController.progress;
	const bool roomExists = Valid(progress.roomId) && GetIDType(progress.roomId) == ReflexID_Room;
	if ( roomExists )
	{
		GoToRoom(progress.roomId, progress.spawnPosition, kSlowTransition);
	}
	else
	{
		LOG(Warning, "Saved game: room ID %u does not exist, the save cannot be continued.\n", progress.roomId.slot);
		gGameController.hasSave = false;
		QuitToMainMenu();
	}
}

static void DrawGuiMenuTitle(const char *title)
{
	GuiPushFont(ID_Font_title);
	GuiText(title, float2{0.0f, 30.0f}, Gui_TopCenter, {1, 1, 1, 1}, 3.0);
	GuiPopFont();
}

static bool DrawGuiMenuOption(const char *text, f32 posY, bool selected)
{
	const float2 itemPos = float2{0.0f, posY};
	const float2 rowPos = itemPos - float2{0.0f, 0.5f * (25.0f - GuiTextHeight())};
	const GuiButtonState button = GuiButton(text, rowPos, float2{(f32)ART_WIDTH, 25.0f}, Gui_TopCenter);
	const bool selectPressed = GetGuiInput().action.press || GetGuiInput().jump.press;
	const bool activated = button.clicked || ( selected && selectPressed );
	if ( activated ) {
		PlaySound(ID_Sound_menu_select);
	}

	const bool focused = !GuiTouchMode() && selected;
	const f32 intensity = focused || button.pressed ? 3.0f : 0.2f;
	GuiText(text, itemPos, Gui_TopCenter, {1, 1, 1, 1}, intensity);
	return activated;
}

static StringId DrawGuiMenu(const char *title, const StringId *options, u32 optionCount)
{
	MenuNavigation &navigation = gGameController.menuNavigation;
	NavigateMenu(navigation, optionCount);

	StringId activatedOption = Str_None;
	if ( GetGuiInput().menu.press ) {
		activatedOption = Str_Back;
	}

	GuiPushBox(Gui_TopCenter);

	DrawGuiMenuTitle(title);

	for (i32 i = 0; i < (i32)optionCount; ++i)
	{
		if ( DrawGuiMenuOption(Tr(options[i]), 60.0f + 25.0f * i, navigation.selectedItem == i) )
		{
			activatedOption = options[i];
		}
	}

	GuiPopBox();

	if ( activatedOption != Str_None ) {
		GuiConsumeInput();
	}
	return activatedOption;
}

constexpr StringId MainMenuOptions[] = {
	Str_NewGame,
	Str_Continue,
	Str_Settings,
	Str_Language,
};

constexpr StringId MainMenuOptionsNoSave[] = {
	Str_NewGame,
	Str_Settings,
	Str_Language,
};

REFLEX()
void DrawGui(MainMenu &menu)
{
	const StringId *options = MainMenuOptions;
	u32 optionCount = ARRAY_COUNT(MainMenuOptions);
	if ( !gGameController.hasSave )
	{
		options = MainMenuOptionsNoSave;
		optionCount = ARRAY_COUNT(MainMenuOptionsNoSave);
	}

	switch ( DrawGuiMenu("ILU", options, optionCount) )
	{
		case Str_NewGame: StartNewGame(); break;
		case Str_Continue: ContinueGame(); break;
		case Str_Language: ChangeLanguage(); break;
		case Str_Back: PlatformMinimize(); break;
		default:;
	}
}

constexpr StringId PauseMenuOptions[] = {
	Str_Resume,
	Str_Settings,
	Str_QuitToMenu,
};

REFLEX()
void DrawGui(PauseMenu &menu)
{
	switch ( DrawGuiMenu(Tr(Str_Paused), PauseMenuOptions, ARRAY_COUNT(PauseMenuOptions)) )
	{
		case Str_Back:
		case Str_Resume: ResumeGame(); break;
		case Str_QuitToMenu: QuitToMainMenu(); break;
		default:;
	}
}

REFLEX()
void OnRoomEnter(Pickup &pickup)
{
	GetSelf().visible = !HasMilestone(pickup.milestone);
}

REFLEX()
void OnTriggerEnter(Pickup &pickup)
{
	ID otherId = GetOther().id;
	if ( otherId == gGameController.playerId && !HasMilestone(pickup.milestone) )
	{
		AddItem(pickup.item);
		SetMilestone(pickup.milestone);
		SaveProgress(gGameController.progress);
		PlaySound(ID_Sound_menu_move);
		GetSelf().visible = false;
	}
}

REFLEX()
void OnRoomEnter(LockedDoor &lockedDoor)
{
	const bool isOpen = HasMilestone(lockedDoor.milestone);
	if ( isOpen )
	{
		RemoveEntity(lockedDoor.doorId);
		lockedDoor.doorId = NullID;
	}
	else if ( !TryGetEntity(lockedDoor.doorId) )
	{
		const Entity &self = GetSelf();
		const float2 doorPos = self.position.xy;
		lockedDoor.doorId = InstantiatePrefab(ID_Prefab_door, self.roomId, Float3(doorPos + float2{1.0f, 0.0f}, self.position.z));
	}
}

REFLEX()
void OnTriggerStay(LockedDoor &lockedDoor)
{
	const bool isPlayer = GetOther().id == gGameController.playerId;

	if ( isPlayer && !HasMilestone(lockedDoor.milestone) && HasItem(lockedDoor.key) )
	{
		HighlightItem(lockedDoor.key);

		if ( ItemWasUsed(lockedDoor.key) )
		{
			RemoveItem(lockedDoor.key);
			SetMilestone(lockedDoor.milestone);
			SaveProgress(gGameController.progress);
			RemoveEntity(lockedDoor.doorId);
			lockedDoor.doorId = NullID;
			PlaySound(ID_Sound_menu_move);
		}
	}
}

REFLEX()
void Stop(LockedDoor& lockedDoor)
{
	RemoveEntity(lockedDoor.doorId);
	lockedDoor.doorId = NullID;
}

