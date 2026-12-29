
static u32 ScriptDataSize(const Script &script)
{
	return AlignUp((u32)script.reflexStruct->size, SCRIPT_DATA_ALIGN);
}

// Reflected type information lives in the reflex registry, generated from the
// tagged structs. This one only binds the hooks reflex cannot see to those types.
struct ScriptRegistry
{
	u32 scriptCount;
	Script scripts[MAX_SCRIPTS];
};

static ScriptRegistry scriptRegistry = {};

enum ScriptHookScope
{
	ScriptHookScope_ActiveOnly,
	ScriptHookScope_ActiveAndSleepyThrottled,
	ScriptHookScope_AllEntities,
};

struct ScriptHookInfo
{
	const char *name;
	ScriptHookScope scope;
};

// The function name each hook is looked up by and the entities it runs for,
// in ScriptHookType order
static constexpr ScriptHookInfo sScriptHooks[] = {
	{ "Register",       ScriptHookScope_AllEntities },
	{ "Start",          ScriptHookScope_AllEntities },
	{ "Commit",         ScriptHookScope_AllEntities },
	{ "OnRoomEnter",    ScriptHookScope_ActiveOnly },
	{ "Simulate",       ScriptHookScope_ActiveAndSleepyThrottled },
	{ "Follow",         ScriptHookScope_ActiveAndSleepyThrottled },
	{ "DrawGui",        ScriptHookScope_ActiveOnly },
	{ "Stop",           ScriptHookScope_AllEntities },
	{ "OnTriggerEnter", ScriptHookScope_ActiveOnly },
	{ "OnTriggerExit",  ScriptHookScope_ActiveOnly },
	{ "OnTriggerStay",  ScriptHookScope_ActiveOnly },
};
CT_ASSERT(ARRAY_COUNT(sScriptHooks) == ScriptHook_Count);

static void RegisterScript(const ReflexStruct *reflexStruct, const ScriptHook (&hooks)[ScriptHook_Count])
{
	if ( scriptRegistry.scriptCount == ARRAY_COUNT(scriptRegistry.scripts) ) {
		LOG(Warning, "RegisterScript: the script registry is full (%u), <%s> is dropped.\n", MAX_SCRIPTS, reflexStruct->name);
		return;
	}

	// Every reflected member was tagged on purpose, so one the engine cannot
	// store is a mistake worth reporting instead of silently dropping it
	for (u32 i = 0; i < reflexStruct->memberCount; ++i)
	{
		const ReflexMember &member = reflexStruct->members[i];
		if ( ReflexGetTypeSize(member.reflexId) > MAX_PROPERTY_VALUE_SIZE ) {
			LOG(Warning, "RegisterScript: <%s> property <%s> of type <%s> is too large to be stored\n", reflexStruct->name, member.name, member.typeName);
		} else if ( IsIDProperty(member.reflexId) && PropertyIDType(member) == ReflexID_Null ) {
			LOG(Warning, "RegisterScript: <%s> property <%s> is tagged with no ID type (e.g. ILU_PROPERTY(Sprite)), so nothing can be assigned to it in the editor\n", reflexStruct->name, member.name);
		}
	}

	Script &script = scriptRegistry.scripts[scriptRegistry.scriptCount++];
	script = { .reflexStruct = reflexStruct };
	for (u32 hook = 0; hook < ScriptHook_Count; ++hook) {
		script.hooks[hook] = hooks[hook];
	}
}

static u32 FindScriptIndex(const char *name)
{
	// From 1: slot 0 is the null script, which no name resolves to
	for (u32 i = 1; i < scriptRegistry.scriptCount; ++i)
	{
		if ( StrEq( ScriptName(scriptRegistry.scripts[i]), name ) ) {
			return i;
		}
	}
	return U32_MAX;
}

static u32 ScriptSizeClass(u32 size)
{
	ASSERT( size > 0 && size % SCRIPT_DATA_ALIGN == 0 );
	return size / SCRIPT_DATA_ALIGN - 1;
}

// Hands back a zeroed block of exactly `size` bytes, reusing a freed one when the bucket
// has any. Blocks past the last bucket come straight from the arena and never return.
static byte *AllocScriptData(Engine &engine, u32 size)
{
	ScriptDataPool &pool = engine.scriptData;

	if ( size <= MAX_POOLED_SCRIPT_DATA_SIZE )
	{
		const u32 sizeClass = ScriptSizeClass(size);
		if ( ScriptDataBlock *block = pool.freeLists[sizeClass] )
		{
			pool.freeLists[sizeClass] = block->next;
			MemSet(block, size, 0);
			return (byte*)block;
		}
	}

	// PushSize is a plain bump, so the alignment the script data needs is taken here
	const u32 misalignment = (u32)( (u64)(pool.arena.base + pool.arena.used) % SCRIPT_DATA_ALIGN );
	if ( misalignment ) {
		PushSize(pool.arena, SCRIPT_DATA_ALIGN - misalignment);
	}

	return PushZeroSize(pool.arena, size);
}

// The freed block holds the link to the next one, so a bucket costs nothing but its head
static void FreeScriptData(Engine &engine, byte *data, u32 size)
{
	if ( !data || size > MAX_POOLED_SCRIPT_DATA_SIZE ) {
		return;
	}

	ScriptDataPool &pool = engine.scriptData;
	const u32 sizeClass = ScriptSizeClass(size);

	ScriptDataBlock *block = (ScriptDataBlock*)data;
	block->next = pool.freeLists[sizeClass];
	pool.freeLists[sizeClass] = block;
}

static void RunScriptHook(Engine &engine, ID entityId, ScriptComponent &component, ScriptHookType hook, ID otherId = {})
{
	// Set before the hook runs, which may add or remove components and move this one
	if ( hook == ScriptHook_Register ) {
		if ( component.registered ) {
			return;
		}
		component.registered = true;
	} else if ( hook == ScriptHook_Start ) {
		if ( component.started || !component.registered ) {
			return;
		}
		component.started = true;
	} else if ( !component.started ) {
		return;
	} else if ( hook == ScriptHook_Stop ) {
		component.started = false;
		component.registered = false;
	}

	const Script &script = scriptRegistry.scripts[component.structIndex];

	if ( ScriptHook hookFn = script.hooks[hook] )
	{
		Game &game = engine.game;
		const ID prevEntity = game.currentEntity;
		const ID prevOther = game.otherEntity;
		game.currentEntity = entityId;
		game.otherEntity = otherId;

		hookFn(component.data);

		game.currentEntity = prevEntity;
		game.otherEntity = prevOther;
	}
}

void RegisterScripts(Engine &engine)
{
	// Reserved slot 0. For script components without a script assigned
	static const ReflexStruct nullScriptType = { .name = "None" };
	static const ScriptHook nullHooks[ScriptHook_Count] = {};
	RegisterScript(&nullScriptType, nullHooks);

	for (u32 i = ReflexID_StructBegin; i < ReflexID_StructEnd; ++i)
	{
		const ReflexStruct* rstruct = ReflexGetStruct(i);
		if (rstruct && (rstruct->meta.flags & ReflexMetaFlag_Script))
		{
			ScriptHook hooks[ScriptHook_Count];
			for (u32 hook = 0; hook < ScriptHook_Count; ++hook) {
				hooks[hook] = ReflexGetFunctor(rstruct->name, sScriptHooks[hook].name);
			}
			RegisterScript(rstruct, hooks);
		}
	}

	// A reload rebuilds the registry, so every component re-resolves its index by name. A
	// struct whose size changed gets a fresh block, but one that only moved its members
	// around keeps its data and reads it back under the new layout.
	Scene &scene = engine.scene;
	for (u32 i = 0; i < scene.componentPools[ComponentType_Script].count; ++i)
	{
		ScriptComponent &component = scene.scriptComponents[i];
		component.registered = false;

		if ( !component.name ) { // Added, but no script dropped on it yet
			continue;
		}

		const u32 structIndex = FindScriptIndex(component.name);
		if ( structIndex == U32_MAX ) {
			LOG(Warning, "Script <%s> is gone after the reload, its instance stops running.\n", component.name);
			component.structIndex = NULL_SCRIPT;
			continue;
		}

		component.structIndex = (u16)structIndex;

		// The block is exactly the size the old struct was, so a struct that changed
		// across the reload needs a new one. Its contents cannot be carried over.
		const u32 dataSize = ScriptDataSize(scriptRegistry.scripts[structIndex]);
		if ( dataSize != component.dataSize )
		{
			LOG(Warning, "Script <%s> changed size across the reload, its instance is reset.\n", component.name);
			FreeScriptData(engine, component.data, component.dataSize);
			component.dataSize = dataSize;
			component.data = AllocScriptData(engine, dataSize);
		}
	}
}

u32 ScriptCount()
{
	return scriptRegistry.scriptCount;
}

const Script &GetScriptAt(u32 index)
{
	ASSERT( index < scriptRegistry.scriptCount );
	return scriptRegistry.scripts[index];
}

void SetScript(Engine &engine, ScriptComponent &component, const char *scriptName)
{
	const u32 structIndex = FindScriptIndex(scriptName);
	if ( structIndex == U32_MAX ) {
		LOG(Warning, "SetScript: no script named <%s> is registered.\n", scriptName);
		return;
	}

	RunScriptHook(engine, component.entityId, component, ScriptHook_Stop);

	FreeScriptData(engine, component.data, component.dataSize);

	const u32 dataSize = ScriptDataSize(scriptRegistry.scripts[structIndex]);
	component.registered = false;
	component.name = InternString(scriptName);
	component.structIndex = (u16)structIndex;
	component.dataSize = dataSize;
	component.data = AllocScriptData(engine, dataSize);
}

void RemoveScript(Engine &engine, ID entityId)
{
	Scene &scene = engine.scene;

	if ( !HasComponents(scene, entityId, Component_Script) ) {
		return;
	}

	ScriptComponent &component = GetScript(scene, entityId);

	RunScriptHook(engine, entityId, component, ScriptHook_Stop);

	FreeScriptData(engine, component.data, component.dataSize);

	RemoveComponentSlot(scene, entityId, ComponentType_Script);
}

void RunScriptHooks(Engine &engine, ScriptHookType hook)
{
	Scene &scene = engine.scene;
	Game &game = engine.game;
	const ScriptHookScope scope = sScriptHooks[hook].scope;

	// Hooks can remove scripts, which swaps the last one into the hole, so the pass walks the
	// entities that had one when it began. Scripts added meanwhile wait for their Start anyway.
	Scratch scratch;
	const u32 count = scene.componentPools[ComponentType_Script].count;
	ID *entityIds = PushArray(scratch.arena, ID, count);
	for (u32 i = 0; i < count; ++i) {
		entityIds[i] = scene.scriptComponents[i].entityId;
	}

	for (u32 i = 0; i < count; ++i)
	{
		const ID entityId = entityIds[i];
		if ( !HasComponents(scene, entityId, Component_Script) ) {
			continue;
		}

		const u16 entityIndex = GetEntityIndex(scene, entityId);
		const Activity activity = scene.entities[entityIndex].activity;

		if ( scope == ScriptHookScope_AllEntities || activity == Activity_Active )
		{
			RunScriptHook(engine, entityId, GetScript(scene, entityId), hook);
		}
		else if ( scope == ScriptHookScope_ActiveAndSleepyThrottled && activity == Activity_Sleepy &&
		          (game.stepCount + entityIndex) % SLEEPY_STEP_INTERVAL == 0 )
		{
			const f32 stepSeconds = game.deltaSeconds;
			game.deltaSeconds = SLEEPY_STEP_INTERVAL * SIMULATE_SECONDS;
			RunScriptHook(engine, entityId, GetScript(scene, entityId), hook);
			game.deltaSeconds = stepSeconds;
		}
	}
}

struct TriggerEvent
{
	ID triggerId;
	ID otherId;
	ScriptHookType hook;
};

void ResetTriggers(Scene &scene)
{
	for (u32 i = 0; i < scene.componentPools[ComponentType_Trigger].count; ++i) {
		scene.triggerComponents[i].overlapCount = 0;
	}
}

// Calls OnTriggerEnter/OnTriggerExit on the script of each trigger entity whose region a
// collider started or stopped overlapping since the last step, and OnTriggerStay for every
// collider overlapping it, however it got there. The region is anchored at
// the entity position, like a camera region with no offset.
void RunTriggerHooks(Engine &engine)
{
	Scene &scene = engine.scene;
	const u32 triggerCount = scene.componentPools[ComponentType_Trigger].count;
	const u32 colliderCount = scene.componentPools[ComponentType_Collider].count;

	// Appearing inside a trigger is not entering it
	const ID teleportedId = engine.game.teleportedEntity;
	engine.game.teleportedEntity = {};

	if ( triggerCount == 0 ) {
		return;
	}

	// Hooks can add or remove components, which moves them around their pools, so every
	// overlap is resolved first and the hooks only run once nothing points into the pools.
	// A trigger can exit at most every entry it held, and enter and hold at most a full set.
	Scratch scratch;
	TriggerEvent *events = PushArray(scratch.arena, TriggerEvent, triggerCount * 3 * MAX_TRIGGER_OVERLAPS);
	u32 eventCount = 0;

	for (u32 i = 0; i < triggerCount; ++i)
	{
		TriggerComponent &trigger = scene.triggerComponents[i];
		const Entity &triggerEntity = GetEntity(trigger.entityId);
		if ( triggerEntity.activity != Activity_Active ) {
			continue;
		}
		const float2 triggerPos = triggerEntity.position.xy;

		// Exits, including colliders whose entity or component went away
		u32 keptCount = 0;
		for (u32 j = 0; j < trigger.overlapCount; ++j)
		{
			const ID otherId = trigger.overlapIds[j];
			bool inside = false;
			if ( HasComponents(scene, otherId, Component_Collider) && GetEntity(otherId).activity == Activity_Active ) {
				const ColliderComponent &collider = GetCollider(scene, otherId);
				const float2 colliderPos = GetEntity(otherId).position.xy + collider.offset;
				inside = BoxesOverlap(triggerPos, trigger.size, colliderPos, collider.size);
			}

			if ( inside ) {
				trigger.overlapIds[keptCount++] = otherId;
			} else {
				events[eventCount++] = { trigger.entityId, otherId, ScriptHook_TriggerExit };
			}
		}
		trigger.overlapCount = keptCount;

		// Enters
		for (u32 j = 0; j < colliderCount; ++j)
		{
			const ColliderComponent &collider = scene.colliderComponents[j];
			const ID otherId = collider.entityId;
			if ( otherId == trigger.entityId ) {
				continue;
			}

			const Entity &other = GetEntity(otherId);
			if ( other.activity != Activity_Active ) {
				continue;
			}

			const float2 colliderPos = other.position.xy + collider.offset;
			if ( !BoxesOverlap(triggerPos, trigger.size, colliderPos, collider.size) ) {
				continue;
			}

			bool wasInside = false;
			for (u32 k = 0; k < trigger.overlapCount; ++k) {
				wasInside = wasInside || trigger.overlapIds[k] == otherId;
			}
			if ( wasInside ) {
				continue;
			}

			if ( trigger.overlapCount == MAX_TRIGGER_OVERLAPS )
			{
				static bool warned = false;
				if ( !warned ) {
					warned = true;
					LOG(Warning, "RunTriggerHooks: more than %u colliders inside a trigger region, the rest are ignored.\n", MAX_TRIGGER_OVERLAPS);
				}
				continue;
			}

			trigger.overlapIds[trigger.overlapCount++] = otherId;
			if ( otherId != teleportedId ) {
				events[eventCount++] = { trigger.entityId, otherId, ScriptHook_TriggerEnter };
			}
		}

		for (u32 j = 0; j < trigger.overlapCount; ++j) {
			events[eventCount++] = { trigger.entityId, trigger.overlapIds[j], ScriptHook_TriggerStay };
		}
	}

	for (u32 i = 0; i < eventCount; ++i)
	{
		const TriggerEvent &event = events[i];

		// An earlier hook may have removed the entity that was inside
		const bool isGone = event.hook == ScriptHook_TriggerStay && !HasComponents(scene, event.otherId, Component_Collider);

		if ( !isGone && HasComponents(scene, event.triggerId, Component_Script) ) {
			RunScriptHook(engine, event.triggerId, GetScript(scene, event.triggerId), event.hook, event.otherId);
		}
	}
}

