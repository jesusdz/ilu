
static const char * NameFromFilename(const char *name)
{
	// Names are saved as identifiers, which cannot start with a digit
	const bool startsWithDigit = name[0] >= '0' && name[0] <= '9';

	FilePath path = {};
	SPrintf(path.str, "%s%s", startsWithDigit ? "_" : "", name);
	char *extension = nullptr;
	char *ptr = path.str;
	while (*ptr) {
		if (*ptr == '.') {
			*ptr = '_';
			extension = ptr;
		}
		ptr++;
	}
	if (extension) {
		*extension = 0;
	}
	const char *outName = InternString(path.str);
	return outName;
}

// Both null once the selection is gone, and only good for this frame
static Room *EditorGetContextRoom()
{
	Editor &editor = GetEditor();
	const ID roomId = editor.context.roomId;
	Room *room = nullptr;
	if ( roomId ) {
		room = &GetRoom(roomId);
	}
	return room;
}

static Layer *EditorGetContextLayer()
{
	Editor &editor = GetEditor();
	const u32 layerIndex = editor.context.layerIndex;
	Room *room = EditorGetContextRoom();
	Layer *layer = nullptr;
	if ( room && layerIndex < ARRAY_COUNT(room->layers) && room->layers[layerIndex].initialized ) {
		layer = &room->layers[layerIndex];
	}
	return layer;
}

// Null while one of the room's layers is selected instead
static Room *EditorGetSelectedRoom()
{
	Editor &editor = GetEditor();
	Room *room = nullptr;
	if ( editor.inspector.selected.type == EditorSelectedType_Room ) {
		room = EditorGetContextRoom();
	}
	return room;
}

static bool EditorMode3D()
{
	Editor &editor = GetEditor();
	return editor.cameraType == ProjectionPerspective;
}

static bool EditorMode2D()
{
	return !EditorMode3D();
}

static EditorState EditorGetState()
{
	const Engine &engine = GetEngine();
	if ( engine.game.runState != GameStateStopped ) {
		return EditorState_Playing;
	}
	if ( EditorMode3D() ) {
		return EditorState_Edit3D;
	}
	if ( EditorGetContextLayer() != nullptr ) {
		return EditorState_EditTiles;
	}
	return EditorState_EditEntities;
}

static void EditorSetCamera()
{
	Editor &editor = GetEditor();
	SetCamera(editor.camera[editor.cameraType]);
}

static void EditorSetMode3D()
{
	Editor &editor = GetEditor();
	editor.cameraType = ProjectionPerspective;
	EditorSetCamera();
}

static void EditorSetMode2D()
{
	Editor &editor = GetEditor();
	editor.cameraType = ProjectionOrthographic;
	EditorSetCamera();
}

static void EditorPlay()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	if ( GameStart(engine) ) {
		editor.showUI = false;
	}
}

static void EditorStop()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	if ( GameStop(engine) ) {
		EditorSetCamera();
		editor.showUI = true;
	}
}

static Image EditorLoadIcon(const char *filename, const char *name)
{
	Engine &engine = GetEngine();
	const FilePath path = MakePath(ProjectDir, filename);
	ImagePixels imagePixels;
	Scratch scratch;
	ReadImagePixels(scratch.arena, path.str, imagePixels);
	const Image handle = CreateImageFromPixels(engine.gfx, imagePixels, name, false);
	return handle;
}

static Image EditorLoadSnapshot(const char *filepath, const char *name)
{
	Engine &engine = GetEngine();
	ImagePixels imagePixels;
	Scratch scratch;
	ReadImagePixels(scratch.arena, filepath, imagePixels);
	imagePixels = ResizeImagePixels(scratch.arena, imagePixels, 32, 32);
	const Image handle = CreateImageFromPixels(engine.gfx, imagePixels, name, false);
	return handle;
}

static SnapshotNode *EditorGetOrCreateSnapshotNode(const char *filepath)
{
	Editor &editor = GetEditor();
	// First we try to find an existing snapshot for this path
	SnapshotNode *snapshot = editor.snapshots;
	while (snapshot)
	{
		if ( StrEq( snapshot->filepath, filepath ) )
		{
			break;
		}
		snapshot = snapshot->next;
	}

	// If it didn't exist, create a new one
	if ( !snapshot )
	{
		snapshot = PushZeroStruct( GlobalArena, SnapshotNode );
		if (editor.snapshots) {
			snapshot->next = editor.snapshots;
		}
		editor.snapshots = snapshot;
		snapshot->filepath = InternString(filepath);
		snapshot->image = EditorLoadSnapshot(filepath, "editor_snapshot");
	}

	return snapshot;
}

static constexpr ComponentType kIconOrder[] = {
	ComponentType_Light,
	ComponentType_Particles,
	ComponentType_Script,
	ComponentType_CameraRegion,
	ComponentType_Trigger,
};

struct EditorViewportIcon
{
	ID id;
	EditorSelectedType type;
	Image image;
	float3 pos;
	float2 pivot;
};

static constexpr f32 kIconSizePixels = 32.0f;

static f32 EditorViewHalfHeight(const Camera &camera, float3 pos)
{
	if ( camera.projectionType == ProjectionOrthographic ) {
		return camera.height;
	}
	const f32 depth = Dot(FromTo(camera.position, pos), ForwardDirectionFromAngles(camera.orientation));
	return depth * Tan(0.5f * camera.fovy * ToRadians);
}

static u32 EditorEntityIconSlot(const Scene &scene, const Entity &entity)
{
	for (u32 slot = 0; slot < ARRAY_COUNT(kIconOrder); ++slot)
	{
		if ( HasComponents(scene, entity.id, 1u << kIconOrder[slot]) )
		{
			return slot;
		}
	}
	return ARRAY_COUNT(kIconOrder);
}

// Rooms first, so entity icons draw over them and win the pick. Then ordered by
// kIconOrder: consecutive icons share an image and GuiAppendBatch merges them,
// one batch per icon type
static u32 EditorGatherIcons(Arena &arena, EditorViewportIcon *&outIcons)
{
	const Engine &engine = GetEngine();
	const Editor &editor = GetEditor();
	const Scene &scene = engine.scene;

	EditorViewportIcon *icons = PushArray(arena, EditorViewportIcon, scene.roomCount + scene.entityCount);
	u32 iconCount = 0;

	for (u32 i = 0; i < scene.roomCount; ++i)
	{
		const Room &room = scene.rooms[i];
		icons[iconCount++] = {
			.id = room.id,
			.type = EditorSelectedType_Room,
			.image = editor.roomIcon,
			.pos = Float3(Float2(room.pos), 0.0f),
			.pivot = { 0.0f, 0.0f },
		};
	}

	for (u32 pass = 0; pass <= ARRAY_COUNT(kIconOrder); ++pass)
	{
		const u32 slot = pass == 0 ? ARRAY_COUNT(kIconOrder) : pass - 1;
		const ComponentType iconType = pass == 0 ? ComponentType_Count : kIconOrder[slot];
		for (u32 i = 0; i < scene.entityCount; ++i)
		{
			const Entity &entity = scene.entities[i];
			if ( entity.visible && EditorEntityIconSlot(scene, entity) == slot )
			{
				icons[iconCount++] = {
					.id = entity.id,
					.type = EditorSelectedType_Entity,
					.image = editor.gizmoIcons[iconType],
					.pos = entity.position,
					.pivot = { 0.5f, 0.5f },
				};
			}
		}
	}

	outIcons = icons;
	return iconCount;
}

static EditorViewportIcon EditorPickIcon(const int2 mousePixel)
{
	const Editor &editor = GetEditor();
	const Window &window = GetWindow();
	const Camera &camera = editor.camera[editor.cameraType];
	const float3 right = RightDirectionFromAngles(camera.orientation);
	const float3 up = UpDirectionFromAngles(camera.orientation);
	const float2 windowSize = { (f32)window.width, (f32)window.height };
	const f32 aspect = windowSize.x / windowSize.y;
	const float2 mouse = { (f32)mousePixel.x, windowSize.y - (f32)mousePixel.y };

	Scratch scratch;
	EditorViewportIcon *icons;
	const u32 iconCount = EditorGatherIcons(scratch.arena, icons);

	// Reverse draw order, so the icon drawn on top of an overlap is the one picked
	for (u32 i = iconCount; i-- > 0; )
	{
		const EditorViewportIcon &icon = icons[i];
		const f32 halfHeight = EditorViewHalfHeight(camera, icon.pos);
		if ( halfHeight <= 0.0f ) { continue; }

		const float3 toIcon = FromTo(camera.position, icon.pos);
		const float2 ndc = { Dot(toIcon, right) / (halfHeight * aspect), Dot(toIcon, up) / halfHeight };
		const float2 min = 0.5f * (ndc + float2{1, 1}) * windowSize - kIconSizePixels * icon.pivot;
		const float2 max = min + float2{ kIconSizePixels, kIconSizePixels };
		if ( mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y )
		{
			return icon;
		}
	}
	return { .type = EditorSelectedType_None };
}

static void EditorUnselectAll();

static void EditorSaveScene()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();

	if ( engine.game.sceneTxtPath.str[0] )
	{
		SceneSaveTxt(engine, engine.game.sceneTxtPath.str);
	}
	else
	{
		editor.showSaveScene = true;
		editor.buildAfterSave = false;
	}
}

static void EditorBuildPackage()
{
	Engine &engine = GetEngine();
	const FilePath datFilepath = MakePath(DataDir, PACKAGE_FILENAME);
	PackageBuild(engine, engine.game.sceneTxtPath.str, datFilepath.str);
}

static void EditorUpdateUI_MenuBar()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	Graphics &gfx = engine.gfx;
	Scene &scene = engine.scene;

	if ( UI_BeginMenuBar(ui) )
	{
		if (UI_BeginMenu(ui, "File"))
		{
			if ( UI_MenuItem(ui, "New scene") )
			{
				EditorUnselectAll();
				EditorStop();
				SceneRequestNew(engine);
			}

			if ( UI_MenuItem(ui, "Load scene") )
			{
				editor.showLoadScene = true;
			}
			if ( engine.game.runState == GameStateStopped && UI_MenuItem(ui, "Save scene") )
			{
				EditorSaveScene();
			}
			if ( engine.game.runState == GameStateStopped && UI_MenuItem(ui, "Save scene as...") )
			{
				editor.showSaveScene = true;
				editor.buildAfterSave = false;
			}

			UI_Separator(ui);

			if ( UI_MenuItem(ui, "Load package") )
			{
				editor.showLoadPackage = true;
			}

			if ( engine.game.runState == GameStateStopped && UI_MenuItem(ui, "Build package") )
			{
				if ( engine.game.sceneTxtPath.str[0] )
				{
					if ( SceneSaveTxt(engine, engine.game.sceneTxtPath.str) )
					{
						EditorBuildPackage();
					}
				}
				else
				{
					editor.showSaveScene = true;
					editor.buildAfterSave = true;
				}
			}

			UI_Separator(ui);

			if ( UI_MenuItem(ui, "Quit") )
			{
				editor.showQuit = true;
			}
			UI_EndMenu(ui);
		}
		if (UI_BeginMenu(ui, "View"))
		{
			if ( UI_MenuItem(ui, "Outliner", editor.showOutliner) )
			{
				editor.showOutliner = !editor.showOutliner;
			}
			if ( UI_MenuItem(ui, "Assets", editor.showAssets) )
			{
				editor.showAssets = !editor.showAssets;
			}
			if ( UI_MenuItem(ui, "Inspector", editor.showInspector) )
			{
				editor.showInspector = !editor.showInspector;
			}
			if ( UI_MenuItem(ui, "Sprite Sheet", editor.showSpriteSheet) )
			{
				editor.showSpriteSheet = !editor.showSpriteSheet;
			}
			#if USE_PROFILE
			if ( UI_MenuItem(ui, "Profiler", editor.showProfiler) )
			{
				editor.showProfiler = !editor.showProfiler;
			}
			#endif // USE_PROFILE

			UI_Separator(ui);

			if ( UI_MenuItem(ui, "Grid", editor.showGrid) )
			{
				editor.showGrid = !editor.showGrid;
			}
			if ( UI_MenuItem(ui, "Icons", editor.showIcons) )
			{
				editor.showIcons = !editor.showIcons;
			}
			if ( UI_MenuItem(ui, "Colliders", editor.showColliders) )
			{
				editor.showColliders = !editor.showColliders;
			}

			UI_Separator(ui);

			if ( UI_MenuItem(ui, "Settings", editor.showSettings) )
			{
				editor.showSettings = !editor.showSettings;
			}

			UI_EndMenu(ui);
		}
		if (UI_BeginMenu(ui, "Help"))
		{
			if ( UI_MenuItem(ui, "About") )
			{
				editor.showAbout = true;
			}
			UI_EndMenu(ui);
		}

		UI_EndMenuBar(ui);
	}
}

static void EditorUpdateUI_ToolBar()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	Scene &scene = engine.scene;
	EditorContext &context = editor.context;

	if ( UI_BeginToolBar(ui) )
	{
		if ( UI_ButtonIcon(ui, 0) )
		{
			EditorPlay();
		}

		UI_Separator(ui);

		UI_Label(ui, "Camera");

		if ( UI_Radio(ui, "2D", EditorMode2D()) ) {
			EditorSetMode2D();
		}
		if ( UI_Radio(ui, "3D", EditorMode3D()) ) {
			EditorSetMode3D();
		}

		UI_Separator(ui);

		const Room *contextRoom = EditorGetContextRoom();
		const Layer *contextLayer = EditorGetContextLayer();
		if (contextRoom)
		{
			UI_Label(ui, "%s", contextRoom->name);

			if (contextLayer)
			{
				UI_Label(ui, "> %s", contextLayer->name);

				UI_Separator(ui);

				if (contextLayer->isCollider)
				{
					static EditorTool tool = EditorTool_Draw;
					if (UI_Radio(ui, "Solid", context.tool == EditorTool_ColliderSolid)) {
						context.tool = EditorTool_ColliderSolid;
					}
					if (UI_Radio(ui, "Platform", context.tool == EditorTool_ColliderPlatform)) {
						context.tool = EditorTool_ColliderPlatform;
					}
					if (UI_Radio(ui, "Ladder", context.tool == EditorTool_ColliderLadder)) {
						context.tool = EditorTool_ColliderLadder;
					}
					if (UI_Radio(ui, "Erase", context.tool == EditorTool_Erase)) {
						context.tool = EditorTool_Erase;
					}
				}
				else
				{
					static EditorTool tool = EditorTool_Draw;
					if (UI_Radio(ui, "Draw", context.tool == EditorTool_Draw)) {
						context.tool = EditorTool_Draw;
					}
					if (UI_Radio(ui, "Erase", context.tool == EditorTool_Erase)) {
						context.tool = EditorTool_Erase;
					}
				}
			}
		}

		UI_EndToolBar(ui);
	}
}

static void EditorSelectScene()
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.type = EditorSelectedType_Scene;
}

static void EditorSelectRoom(ID roomId)
{
	Editor &editor = GetEditor();
	editor.context.roomId = roomId;
	editor.context.layerIndex = EditorNoLayer;
	editor.inspector.nextSelected.type = EditorSelectedType_Room;
}

static void EditorSelectLayer(ID roomId, u32 layerIndex)
{
	Editor &editor = GetEditor();
	editor.context.roomId = roomId;
	editor.context.layerIndex = layerIndex;
	editor.inspector.nextSelected.type = EditorSelectedType_Layer;
}

static void EditorUnselectLayer(ID roomId, u32 layerIndex)
{
	Editor &editor = GetEditor();
	if (editor.context.roomId == roomId && editor.context.layerIndex == layerIndex) {
		editor.context.layerIndex = EditorNoLayer;
		editor.inspector.nextSelected.type = EditorSelectedType_None;
	}
}

static void EditorSelectEntity(ID entityId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = entityId;
	editor.inspector.nextSelected.type = EditorSelectedType_Entity;
}

static void EditorSelectMaterial(ID materialId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = materialId;
	editor.inspector.nextSelected.type = EditorSelectedType_Material;
}

static void EditorSelectTexture(ID textureId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = textureId;
	editor.inspector.nextSelected.type = EditorSelectedType_Texture;
}

static void EditorSelectFont(ID fontId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = fontId;
	editor.inspector.nextSelected.type = EditorSelectedType_Font;
}

static void EditorSelectSound(ID soundId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = soundId;
	editor.inspector.nextSelected.type = EditorSelectedType_Sound;
}

static void EditorSelectMusic(ID musicId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = musicId;
	editor.inspector.nextSelected.type = EditorSelectedType_Music;
}

static void EditorSelectSprite(ID spriteId)
{
	Editor &editor = GetEditor();
	editor.context.spriteId = spriteId;
	editor.inspector.nextSelected.id = spriteId;
	editor.inspector.nextSelected.type = EditorSelectedType_Sprite;
}

static void EditorSelectPrefab(ID prefabId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = prefabId;
	editor.inspector.nextSelected.type = EditorSelectedType_Prefab;
}

static void EditorSelectParticleEffect(ID particleEffectId)
{
	Editor &editor = GetEditor();
	editor.inspector.nextSelected.id = particleEffectId;
	editor.inspector.nextSelected.type = EditorSelectedType_ParticleEffect;
}


static void EditorSelectFileImage(FileNode *node)
{
	Editor &editor = GetEditor();
	editor.context.selectedFile = node;
	editor.inspector.nextSelected.file = node;
	editor.inspector.nextSelected.type = EditorSelectedType_FileImage;
}

static void EditorSelectFileSound(FileNode *node)
{
	Editor &editor = GetEditor();
	editor.context.selectedFile = node;
	editor.inspector.nextSelected.file = node;
	editor.inspector.nextSelected.type = EditorSelectedType_FileSound;
}

static void EditorSelectFileMusic(FileNode *node)
{
	Editor &editor = GetEditor();
	editor.context.selectedFile = node;
	editor.inspector.nextSelected.file = node;
	editor.inspector.nextSelected.type = EditorSelectedType_FileMusic;
}

static void EditorSelectFileUnknown(FileNode *node)
{
	Editor &editor = GetEditor();
	editor.context.selectedFile = node;
	editor.inspector.nextSelected.file = node;
	editor.inspector.nextSelected.type = EditorSelectedType_FileUnknown;
}

static void EditorUpdateInspectedAsset()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	EditorInspector &inspector = editor.inspector;

	const bool selectionMoved =
		inspector.selected.type != inspector.nextSelected.type ||
		inspector.selected.value != inspector.nextSelected.value;

	if ( !selectionMoved ) {
		return;
	}

	AudioStopAll(engine.audio);
	inspector.voiceHandle = INVALID_VOICE_HANDLE;

	// All three share a union, only the one `selected` names is live
	if (inspector.selected.type == EditorSelectedType_FileImage) {
		WaitDeviceIdle(gpu);
		RemoveTexture(engine.gfx, inspector.tmpTextureId);
	}
	if (inspector.selected.type == EditorSelectedType_FileSound) {
		RemoveSound(inspector.tmpSoundId);
	}
	if (inspector.selected.type == EditorSelectedType_FileMusic) {
		DestroyMusic(inspector.tmpMusicId);
	}
	inspector.tmpTextureId = {};

	inspector.selected.type = inspector.nextSelected.type;
	inspector.selected.value = inspector.nextSelected.value;

	const bool selectedFile =
		inspector.selected.type >= EditorSelectedType_FileBegin &&
		inspector.selected.type <= EditorSelectedType_FileEnd &&
		inspector.selected.file != nullptr;

	if ( !selectedFile ) {
		return;
	}

	const char *filename = inspector.selected.file->filename;

	if (inspector.selected.type == EditorSelectedType_FileImage) {
		const Texture desc = {
			.name = InternString("inspected_image"),
			.filename = filename,
			.mipmap = true,
			.flags = AssetFlag_DontSave,
		};
		inspector.tmpTextureId = CreateTexture(engine.gfx, desc);
	}
	else if (inspector.selected.type == EditorSelectedType_FileSound) {
		const Sound desc = {
			.name = InternString("inspected_sound"),
			.filename = filename,
			.flags = AssetFlag_DontSave,
		};
		inspector.tmpSoundId = CreateSound(engine.audio, desc);
	}
	else if (inspector.selected.type == EditorSelectedType_FileMusic) {
		const Music desc = {
			.name = InternString("inspected_music_file"),
			.filename = filename,
			.flags = AssetFlag_DontSave,
		};
		inspector.tmpMusicId = CreateMusic(engine.audio, desc);
	}
}

static void EditorUnselectAll()
{
	Editor &editor = GetEditor();

	editor.context.selectedFile = nullptr;
	editor.context.roomId = {};
	editor.context.layerIndex = EditorNoLayer;
	editor.context.spriteId = {};
	editor.spriteSheet.textureId = {};
	editor.inspector.nextSelected.value = 0;
	editor.inspector.nextSelected.type = EditorSelectedType_None;
	editor.inspector.voiceHandle = INVALID_VOICE_HANDLE;
}

static void EditorRepointSpritesToDefaultTexture(Engine &engine, ID textureId)
{
	Scene &scene = engine.scene;
	for (u32 i = 0; i < scene.spriteCount; ++i)
	{
		Sprite &sprite = scene.sprites[i];
		if ( !Valid(sprite.textureId) )// == textureId )
		{
			LOG(Warning, "Sprite <%s> lost the texture it refers to, falling back to the default one.\n", sprite.name);
			sprite.textureId = engine.gfx.defaultTexture;
		}
	}
}

static void EditorRemoveSelection()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();

	const EditorSelection selection = editor.inspector.nextSelected;

	if ( !( selection.type >= EditorSelectedType_AssetBegin && selection.type <= EditorSelectedType_AssetEnd ) ) {
		return;
	}

	const ID assetId = selection.id;
	if ( IsBuiltin(assetId) ) {
		return;
	}

	switch ( selection.type )
	{
		case EditorSelectedType_Entity:
			RemoveEntity(engine, assetId);
			break;

		case EditorSelectedType_Material:
			RemoveMaterial(engine.gfx, assetId);
			break;

		case EditorSelectedType_Texture:
			RemoveTexture(engine.gfx, assetId);
			EditorRepointSpritesToDefaultTexture(engine, assetId);
			break;

		case EditorSelectedType_Font:
			RemoveFont(engine.gfx, assetId);
			break;

		case EditorSelectedType_Sound:
			RemoveSound(assetId);
			break;

		case EditorSelectedType_Music:
			if ( engine.audio.requestedMusic == assetId ) {
				MusicStop(engine.audio);
			}
			DestroyMusic(assetId);
			break;

		case EditorSelectedType_Sprite:
			RemoveSprite(engine.scene, assetId);
			break;

		case EditorSelectedType_Prefab:
			RemovePrefab(engine.scene, assetId);
			break;

		case EditorSelectedType_ParticleEffect:
			RemoveParticleEffect(engine.scene, assetId);
			break;

		default:
			break;
	}

	EditorUnselectAll();
}

static void EditorRemoveAsset(EditorSelectedType type, ID assetId)
{
	Editor &editor = GetEditor();
	const EditorSelection previous = editor.inspector.nextSelected;

	editor.inspector.nextSelected.type = type;
	editor.inspector.nextSelected.id = assetId;
	EditorRemoveSelection();

	if ( !(previous.type == type && previous.id == assetId) ) {
		editor.inspector.nextSelected = previous;
	}
}

static void EditorAssetContextMenu(const char *name, EditorSelectedType type, ID assetId)
{
	Engine &engine = GetEngine();
	UI &ui = engine.ui;

	if ( IsBuiltin(assetId) ) { return; }

	UI_PushID(ui, assetId.slot);
	if (UI_BeginContextMenu(ui, name))
	{
		if (type == EditorSelectedType_Entity && UI_MenuItem(ui, "Create prefab"))
		{
			Scratch scratch;
			ComponentDescPool componentPool = { .arena = &scratch.arena };
			PropertyDescPool propertyPool = { .arena = &scratch.arena };

			EntityDesc entityDesc = GetEntityDesc(engine, assetId);
			entityDesc.components = GatherEntityComponentDescs(engine, assetId, componentPool, propertyPool);
			entityDesc.id = {}; // The prefab holds a template, not this entity's own identity
			entityDesc.pos = {}; // Instances are placed relative to where the prefab is dropped

			PrefabDesc prefabDesc = {};
			prefabDesc.name = entityDesc.name;
			prefabDesc.entities = { .array = &entityDesc, .count = 1, .capacity = 1 };

			CreatePrefab(engine, prefabDesc);
		}
		if (UI_MenuItem(ui, "Delete"))
		{
			EditorRemoveAsset(type, assetId);
		}
		UI_EndContextMenu(ui);
	}
	UI_PopID(ui);
}

static void EditorIDDragSource(ID id, Image image, float4 uvRect = {0, 0, 1, 1})
{
	UI &ui = GetEngine().ui;
	UI_DragAndDropSource(ui, ReflexGetTypeName(GetIDType(id)), UI_Payload(id.slot), image, uvRect);
}

static void EditorEntityDropTarget(ID roomId, ID layerId)
{
	Engine &engine = GetEngine();
	UI &ui = engine.ui;

	if ( UI_DragAndDropTarget(ui, ReflexGetTypeName(ReflexID_Entity)) )
	{
		const ID droppedId = { UI_DragAndDropPayload(ui).uvalue };
		if ( droppedId ) {
			Entity &entity = GetEntity(droppedId);
			entity.roomId = roomId;
			entity.layerId = layerId;
		}
	}
}

struct EditorAddEntityItem
{
	ComponentType type;
	const char *label;
	const char *entityName;
};

static constexpr EditorAddEntityItem kAddEntityItems[] = {
	{ ComponentType_Sprite,       "Add sprite",        "sprite" },
	{ ComponentType_Light,        "Add light",         "light" },
	{ ComponentType_Particles,    "Add particles",     "particles" },
	{ ComponentType_Script,       "Add script",        "script" },
	{ ComponentType_Collider,     "Add collider",      "collider" },
	{ ComponentType_Trigger,      "Add trigger",       "trigger" },
	{ ComponentType_CameraRegion, "Add camera region", "camera_region" },
	{ ComponentType_Rope,         "Add rope",          "rope" },
	{ ComponentType_Model,        "Add model",         "model" },
};
CT_ASSERT(ARRAY_COUNT(kAddEntityItems) == ComponentType_Count);

static ID EditorAddEntity(const char *name, ID roomId, ID layerId, float2 worldPos)
{
	const EntityDesc entityDesc = {
		.name = InternString(name),
		.roomId = roomId,
		.layerId = layerId,
		.pos = Float3(worldPos, 0.0),
		.scale = 1.0f,
	};
	const ID entityId = CreateEntity(GetEngine(), entityDesc);
	EditorSelectEntity(entityId);
	return entityId;
}

static void EditorAddEntityMenuItems(ID roomId, ID layerId, float2 worldPos)
{
	Engine &engine = GetEngine();
	UI &ui = engine.ui;

	if ( UI_MenuItem(ui, "Add empty") ) {
		EditorAddEntity("empty", roomId, layerId, worldPos);
	}

	for (u32 i = 0; i < ARRAY_COUNT(kAddEntityItems); ++i)
	{
		const EditorAddEntityItem &item = kAddEntityItems[i];
		if ( UI_MenuItem(ui, item.label) )
		{
			const ID entityId = EditorAddEntity(item.entityName, roomId, layerId, worldPos);
			AddComponent(engine, entityId, item.type);
		}
	}
}

// The outliner has no position to add entities at: the center of the view, or the center
// of the room when the view is looking somewhere else
static float2 EditorOutlinerAddPos(const Room *room)
{
	float2 pos = GetEditor().camera[ProjectionOrthographic].position.xy;
	if ( room )
	{
		const float4 bounds = RoomOuterBounds(*room);
		const bool isRoomInView = pos.x >= bounds.x && pos.x < bounds.z && pos.y >= bounds.y && pos.y < bounds.w;
		if ( !isRoomInView ) {
			pos = 0.5f * (bounds.xy + bounds.zw);
		}
	}
	return Floor(pos);
}

static void EditorOutlinerEntity(const Entity &entity)
{
	Editor &editor = GetEditor();
	UI &ui = GetEngine().ui;

	if ( UI_Button(ui, entity.name) ) {
		EditorSelectEntity(entity.id);
	}
	EditorIDDragSource(entity.id, editor.iconAsset);
	EditorAssetContextMenu("EntityContext", EditorSelectedType_Entity, entity.id);
}

static void EditorUpdateUI_Outliner()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	Scene &scene = engine.scene;
	Graphics &gfx = engine.gfx;
	Audio &audio = engine.audio;
	Game &game = engine.game;

	constexpr uint2 size = {250, 500};
	UI_SetNextWindowDefaultSize(ui, size);
	UI_SetNextWindowAnchor(ui, {0,0});
	UI_SetNextWindowDefaultDisplacement(ui, {10, 50});

	UI_BeginWindow(ui, "Outliner", &editor.showOutliner);

	if ( UI_Section(ui, "Hierarchy") )
	{
		Scratch scratch;
		Entity **entities = PushArray(scratch.arena, Entity*, MAX_ENTITIES);

		UI_BeginLayout(ui, UILayout_Horizontal);
		bool sceneIsOpen;
		if (UI_TreeNode(ui, "Scene", &scene, &sceneIsOpen))
		{
			EditorSelectScene();
		}
		EditorEntityDropTarget(NullID, NullID); // The way back out of a room
		if (UI_BeginContextMenu(ui, "SceneContext"))
		{
			if (UI_MenuItem(ui, "Create room"))
			{
				CreateRoom(engine);
			}
			UI_Separator(ui);
			EditorAddEntityMenuItems(NullID, NullID, EditorOutlinerAddPos(nullptr));
			UI_EndContextMenu(ui);
		}

		UI_EndLayout(ui);

		if (sceneIsOpen)
		{
			UI_Indent(ui);

			UIID roomIndex = 0;
			for (u32 roomIdx = 0; roomIdx < scene.roomCount; ++roomIdx)
			{
				Room &room = scene.rooms[roomIdx];

				UI_BeginLayout(ui, UILayout_Horizontal);
				bool roomIsOpen;
				if (UI_TreeNode(ui, room.name, &room, &roomIsOpen))
				{
					EditorSelectRoom(scene.rooms[roomIdx].id);
				}
				EditorIDDragSource(room.id, editor.iconAsset);
				EditorEntityDropTarget(room.id, NullID);
				UI_PushID(ui, roomIndex++);
				if (UI_BeginContextMenu(ui, "RoomContext"))
				{
					if (UI_MenuItem(ui, "Create layer"))
					{
						f32 minDepth = 0.0f;
						for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i) {
							if ( room.layers[i].initialized ) {
								minDepth = Min(minDepth, room.layers[i].depth);
							}
						}
						const LayerDesc desc = {
							.name = "Layer",
							.visible = true,
							.isCollider = false,
							.depth = Max(minDepth - 1.0f, LAYER_DEPTH_FAR),
						};
						CreateLayer(room, desc);
					}
					if (UI_MenuItem(ui, "Set default"))
					{
						SetDefaultRoom(engine, scene.rooms[roomIdx].id);
					}
					if (UI_MenuItem(ui, "Delete room"))
					{
						RemoveRoom(engine, scene.rooms[roomIdx].id);
					}
					UI_Separator(ui);
					EditorAddEntityMenuItems(room.id, NullID, EditorOutlinerAddPos(&room));
					UI_EndContextMenu(ui);
				}
				UI_PopID(ui);
				UI_EndLayout(ui);

				if (roomIsOpen)
				{
					UI_Indent(ui);

					for (u32 layerIndex = 0; layerIndex < ARRAY_COUNT(room.layers); ++layerIndex)
					{
						Layer &layer = room.layers[layerIndex];
						if (!layer.initialized) { continue; }

						UI_BeginLayout(ui, UILayout_Horizontal);

						bool layerIsOpen;
						// Keyed on the name within the room rather than on &layer: the slot address
						// changes when layers are reordered, which would leave the expanded state
						// behind with the slot instead of following the layer. The seed is the layer
						// array and not &room, so a layer named after its room does not collide with
						// the room's own node.
						if  (UI_TreeNode(ui, layer.name, &room.layers, &layerIsOpen))
						{
							EditorSelectLayer(scene.rooms[roomIdx].id, layerIndex);
						}
						EditorEntityDropTarget(room.id, layer.id);
						UI_PushID(ui, layer.id.slot);
						if (UI_BeginContextMenu(ui, "LayerContext"))
						{
							EditorAddEntityMenuItems(room.id, layer.id, EditorOutlinerAddPos(&room));
							UI_EndContextMenu(ui);
						}
						UI_PopID(ui);

						UI_SetCursorPosXFromRight(ui, 110);
						UI_ToggleIcon(ui, EditorIcon_Eye, &layer.visible);
						const bool moveDown = UI_ButtonIcon(ui, EditorIcon_Down);
						const bool moveUp = UI_ButtonIcon(ui, EditorIcon_Up);
						const bool removeLayer = !layer.isBase && UI_ButtonIcon(ui, EditorIcon_X);

						UI_EndLayout(ui);

						if ( layerIsOpen )
						{
							for (u32 i = 0; i < scene.entityCount; ++i)
							{
								const Entity &entity = scene.entities[i];

								if ( entity.roomId == room.id && entity.layerId == layer.id ) {
									EditorOutlinerEntity(entity);
								}
							}
						}

						const ID roomId = scene.rooms[roomIdx].id;

						if (moveDown || moveUp)
						{
							// The layer changes slot, so the selection, which holds its index in
							// the array, has to follow it to where it landed.
							const bool wasSelected = editor.context.roomId == roomId &&
								editor.context.layerIndex == layerIndex;
							const u32 movedIndex = MoveLayer(room, layerIndex, moveDown ? 1 : -1);
							if (wasSelected) {
								EditorSelectLayer(roomId, movedIndex);
							}
							break;
						}

						if (removeLayer)
						{
							EditorUnselectLayer(roomId, layerIndex);
							RemoveLayer(room, layerIndex);
							break;
						}
					}

					for (u32 i = 0; i < scene.entityCount; ++i)
					{
						const Entity &entity = scene.entities[i];
						const bool hasLayer = Valid(entity.layerId) && GetLayerRoom(GetLayer(entity.layerId)).id == room.id;

						if ( entity.roomId == room.id && !hasLayer ) {
							EditorOutlinerEntity(entity);
						}
					}

					UI_Unindent(ui);
				}
			}

			for (u32 i = 0; i < scene.entityCount; ++i)
			{
				const Entity &entity = scene.entities[i];

				if ( !entity.roomId ) {
					EditorOutlinerEntity(entity);
				}
			}

			UI_Unindent(ui);
		}
	}

	if ( UI_Section(ui, "Sprites") )
	{
		static ID selectedSprite = {};

		UI_BeginLayout(ui, UILayout_ItemBrowser);

		for (u32 i = 0; i < scene.spriteCount; ++i)
		{
			const Sprite &sprite = scene.sprites[i];
			const ID spriteId = sprite.id;
			const Texture &texture = GetTexture(sprite.textureId);
			const UIWidgetFlags flags = selectedSprite == spriteId ? UIWidgetFlag_Outline : UIWidgetFlag_None;
			const float2 uvPos = Float2(sprite.pos)/Float2(texture.size);
			const float2 uvSize = Float2(sprite.size)/Float2(texture.size);
			const float4 uvRect = Float4(uvPos, uvSize);

			if (UI_Image(ui, texture.image, float2{32, 32}, flags, uvRect))
			{
				EditorSelectSprite(spriteId);
				selectedSprite = spriteId;
			}

			EditorIDDragSource(spriteId, texture.image, uvRect);

			EditorAssetContextMenu("SpriteContext", EditorSelectedType_Sprite, spriteId);
		}

		UI_EndLayout(ui);
	}

	if ( UI_Section(ui, "Prefabs") )
	{
		for (u32 i = 0; i < scene.prefabCount; ++i)
		{
			const Prefab &prefab = scene.prefabs[i];

			if ( UI_Button(ui, prefab.name) ) {
				EditorSelectPrefab(prefab.id);
			}

			EditorIDDragSource(prefab.id, editor.iconAsset);

			EditorAssetContextMenu("PrefabContext", EditorSelectedType_Prefab, prefab.id);
		}
	}

	if ( UI_Section(ui, "ParticleEffects") )
	{
		for (u32 i = 0; i < scene.particleEffectCount; ++i)
		{
			const ParticleEffect &desc = scene.particleEffects[i];

			if ( UI_Button(ui, desc.name) ) {
				EditorSelectParticleEffect(desc.id);
			}

			EditorIDDragSource(desc.id, editor.iconAsset);

			EditorAssetContextMenu("ParticleEffectContext", EditorSelectedType_ParticleEffect, desc.id);
		}

		if ( UI_Button(ui, "Create particle effect") )
		{
			const ParticleEffect desc = {
				.name = "fx",
				.color = { .min = { 1.0f, 1.0f, 1.0f, 1.0f }, .max = { 1.0f, 1.0f, 1.0f, 0.0f } },
				.intensity = { .min = 1.0f, .max = 1.0f },
				.size = { .min = 1.0f, .max = 1.0f },
				.rate = 20.0f,
				.loop = 1,
				.lifetime = { .min = 1.0f, .max = 1.0f },
				.speed = { .min = 1.0f, .max = 1.0f },
				.angle = { .min = 0.0f, .max = 360.0f },
				.worldSpace = 1,
			};
			const ID effectId = CreateParticleEffect(engine, desc);
			if ( effectId ) {
				EditorSelectParticleEffect(effectId);
			}
		}
	}

	if ( UI_Section(ui, "Materials") )
	{
		for (u32 i = 0; i < gfx.materialCount; ++i)
		{
			const Material &desc = gfx.materials[i];

			if ( UI_Button(ui, desc.name) ) {
				EditorSelectMaterial(desc.id);
			}

			EditorIDDragSource(desc.id, editor.iconAsset);

			EditorAssetContextMenu("MaterialContext", EditorSelectedType_Material, desc.id);
		}
	}

	if ( UI_Section(ui, "Textures") )
	{
		static ID selectedHandle = {};
		UI_BeginLayout(ui, UILayout_ItemBrowser);
		for (u16 i = 0; i < gfx.textureCount; ++i)
		{
			const Texture &texture = gfx.textures[i];
			const Texture &desc = texture;

			if ( (desc.flags & AssetFlag_DontSave) && !(desc.flags & AssetFlag_Builtin) ) { continue; }

			const ID textureId = desc.id;
			const UIWidgetFlags flags = selectedHandle == textureId ? UIWidgetFlag_Outline : UIWidgetFlag_None;

			if (UI_Image(ui, texture.image, float2{32, 32}, flags))
			{
				EditorSelectTexture(textureId);
				selectedHandle = textureId;
			}

			EditorIDDragSource(textureId, texture.image);

			EditorAssetContextMenu("TextureContext", EditorSelectedType_Texture, textureId);
		}
		UI_EndLayout(ui);
	}

	if ( UI_Section(ui, "Fonts") )
	{
		for (u32 i = 0; i < gfx.fontCount; ++i)
		{
			const Font &font = gfx.fonts[i];

			if ( font.flags & AssetFlag_Builtin ) { continue; }

			if ( UI_Button(ui, font.name) ) {
				EditorSelectFont(font.id);
			}

			EditorIDDragSource(font.id, editor.iconAsset);

			EditorAssetContextMenu("FontContext", EditorSelectedType_Font, font.id);
		}
	}

	if ( UI_Section(ui, "Sounds") )
	{
		for (u32 i = 0; i < audio.soundCount; ++i)
		{
			const Sound &desc = audio.sounds[i];

			if ( UI_Button(ui, desc.name) ) {
				EditorSelectSound(desc.id);
			}
			EditorIDDragSource(desc.id, editor.iconAsset);
			EditorAssetContextMenu("SoundContext", EditorSelectedType_Sound, desc.id);
		}
	}

	if ( UI_Section(ui, "Music") )
	{
		for (u32 i = 0; i < audio.musicCount; ++i)
		{
			const Music &desc = audio.musics[i];

			if ( UI_Button(ui, desc.name) ) {
				EditorSelectMusic(desc.id);
			}
			EditorIDDragSource(desc.id, editor.iconAsset);
			EditorAssetContextMenu("MusicContext", EditorSelectedType_Music, desc.id);
		}
	}

	if ( UI_Section(ui, "Scripts") )
	{
		for (u32 i = 1; i < ScriptCount(); ++i)
		{
			const Script &script = GetScriptAt(i);
			UI_TreeNode(ui, ScriptName(script), nullptr, nullptr, UITreeNodeFlag_Leaf);
			UI_DragAndDropSource(ui, "Script", UI_Payload((void*)&script), editor.iconAsset );
		}
	}

	UI_EndWindow(ui);
}


static bool IsWavFile(const char *filename)
{
	const bool isWav = HasFileExtension(filename, "wav");
	return isWav;
}

static bool IsMusicFile(const char *filename)
{
	const bool isMusic =
		HasFileExtension(filename, "mod") ||
		HasFileExtension(filename, "s3m") ||
		HasFileExtension(filename, "xm");
	return isMusic;
}

static bool IsImgFile(const char *filename)
{
	const bool isImg =
		HasFileExtension(filename, "png") ||
		HasFileExtension(filename, "bmp") ||
		HasFileExtension(filename, "jpg");
	return isImg;
}

static void EditorUpdateUI_Assets()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	Graphics &gfx = engine.gfx;
	Scene &scene = engine.scene;
	EditorContext &context = editor.context;
	EditorInspector &inspector = editor.inspector;

	constexpr uint2 size = {500, 200};
	constexpr float2 displacement = {10, -10};
	UI_SetNextWindowDefaultSize(ui, size);
	UI_SetNextWindowAnchor(ui, {0, 1});
	UI_SetNextWindowDefaultDisplacement(ui, displacement);

	UI_BeginWindow(ui, "Assets", &editor.showAssets);

	UI_BeginLayout(ui, UILayout_ItemBrowser);

	static char selectedName[MAX_PATH_LENGTH] = {};
	FilePath path;

	FileNode *node = editor.root;
	while (node)
	{
		const bool isImg = node->type == FileNodeType_Image;
		const bool isMusic = node->type == FileNodeType_Music;
		const bool isWav = node->type == FileNodeType_Sound;

		path = MakePath(AssetDir, node->filename);

		// For images, we get a snapshot
		Image iconImg = editor.iconImg;
		if ( isImg ) {
			SnapshotNode *snapshot = EditorGetOrCreateSnapshotNode(path.str);
			if ( snapshot ) {
				iconImg = snapshot->image;
			}
		}

		const Image icon =
			isWav ? editor.iconWav :
			isMusic ? editor.iconMod :
			isImg ? iconImg :
			editor.iconAsset;

		const bool isSelected = context.selectedFile ? StrEq(path.str, context.selectedFile->filename) : false;
		const UIWidgetFlags flags = isSelected ? UIWidgetFlag_Outline : UIWidgetFlag_None;

		if ( UI_Image(ui, icon, float2{32,32}, flags) )
		{
			if ( isWav )
			{
				EditorSelectFileSound(node);
			}
			else if ( isMusic )
			{
				EditorSelectFileMusic(node);
			}
			else if ( isImg )
			{
				EditorSelectFileImage(node);
			}
			else
			{
				EditorSelectFileUnknown(node);
			}
		}

		UI_DragAndDropSource(ui, "FileNode", UI_Payload(node), icon );

		node = node->next;
	}

	UI_EndLayout(ui);

	UI_EndWindow(ui);
}

static void EditorUpdateUI_SpriteSheet()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	Graphics &gfx = engine.gfx;
	Scene &scene = engine.scene;
	EditorSpriteSheet &sheet = editor.spriteSheet;

	constexpr uint2 size = {320, 560};
	UI_SetNextWindowDefaultSize(ui, size);
	UI_SetNextWindowAnchor(ui, {1, 0});
	UI_SetNextWindowDefaultDisplacement(ui, {-220, 50});

	UI_BeginWindow(ui, "Sprite Sheet", &editor.showSpriteSheet);

	UI_SeparatorLabel(ui, "Texture");
	{
		UI_BeginLayout(ui, UILayout_ItemBrowser);
		for (u16 i = 0; i < gfx.textureCount; ++i)
		{
			const Texture &texture = gfx.textures[i];
			const Texture &desc = texture;
			const ID textureId = desc.id;
			if ( desc.flags & AssetFlag_DontSave ) {
				continue;
			}

			const UIWidgetFlags flags = textureId == sheet.textureId ? UIWidgetFlag_Outline : UIWidgetFlag_None;

			if ( UI_Image(ui, texture.image, float2{32, 32}, flags) )
			{
				sheet.textureId = textureId;
				sheet.view.scroll = {};
			}
		}
		UI_EndLayout(ui);
	}

	if ( sheet.textureId )
	{
		const Texture &texture = GetTexture(sheet.textureId);

		UI_SeparatorLabel(ui, "Texture");

		UI_Text(ui, "Name", "%s", texture.name);
		UI_Text(ui, "Size", "%u x %u", texture.size.x, texture.size.y);

		UI_SeparatorLabel(ui, "Sprite sheet");
		{
			u32 sheetSpriteCount = 0;
			for (u32 i = 0; i < scene.spriteCount; ++i) {
				if ( scene.sprites[i].textureId == sheet.textureId ) {
					sheetSpriteCount++;
				}
			}
			UI_Text(ui, "Sprite count", "%u", sheetSpriteCount);

			// One cell is the smallest region that can be picked: sprite offsets snap to
			// it and sprite sizes are whole multiples of it
			static const char *gridSizes[] = { "1", "2", "4", "8", "16", "32", "64" };
			static const u32 gridValues[] = { 1, 2, 4, 8, 16, 32, 64 };

			static u32 gridEnum = 4;
			UI_Combo(ui, "Grid size", gridSizes, ARRAY_COUNT(gridSizes), &gridEnum);
			const u32 grid = gridValues[gridEnum];

			static const char *zoomNames[] = { "1x", "2x", "4x", "8x" };
			static const f32 zoomValues[] = { 1.0f, 2.0f, 4.0f, 8.0f };

			u32 zoomEnum = 0;
			while ( zoomEnum + 1 < ARRAY_COUNT(zoomValues) && zoomValues[zoomEnum] < sheet.view.zoom ) {
				zoomEnum++;
			}
			UI_Combo(ui, "Zoom", zoomNames, ARRAY_COUNT(zoomNames), &zoomEnum);
			sheet.view.zoom = zoomValues[zoomEnum];

			static bool spritesheetDrag = false;
			static uint2 spriteRelPos = {};
			static uint2 spriteSize = {};

			if ( spriteSize.x > 0 && spriteSize.y > 0 )
			{
				UI_Text(ui, "Region", "%u, %u (%u x %u)",
						spriteRelPos.x, spriteRelPos.y, spriteSize.x, spriteSize.y);

				if ( UI_Button(ui, "Create sprite") )
				{
					if ( FindSprite(scene, sheet.textureId, spriteRelPos, spriteSize) )
					{
						LOG(Warning, "A sprite already covers that region of %s.\n", texture.name);
					}
					else if ( scene.spriteCount >= MAX_SPRITES )
					{
						LOG(Warning, "Sprite limit reached (%u).\n", MAX_SPRITES);
					}
					else
					{
						const Sprite desc = {
							.name = InternString(texture.name),
							.textureId = texture.id,
							.pos = spriteRelPos,
							.size = spriteSize,
						};
						CreateSprite(engine, desc);
					}
				}
			}

			const UIWindow &window = UI_GetCurrentWindow(ui);
			const float2 textureSize = Float2(texture.size);
			const float2 cursorPos = UI_GetCursorPos(ui);
			const float2 available = {
				UI_GetContainerSize(window).x,
				Max(window.containerPos.y + window.containerSize.y - cursorPos.y, 64.0f),
			};

			UI_ImageView(ui, texture.image, textureSize, available, sheet.view, UIWidgetFlag_Outline);

			// Cell under the cursor, clamped so a whole cell always fits inside the
			// texture and the sprite never samples past the edge of its sheet
			const float2 maxLocal = Max(float2{0, 0}, textureSize - float2{(f32)grid, (f32)grid});
			const float2 local = Min(Max(UI_ImageViewToImage(sheet.view, Float2(UI_MousePos(ui))), float2{0, 0}), maxLocal);
			const uint2 cell = { AlignDown((u32)local.x, grid), AlignDown((u32)local.y, grid) };

			if (UI_LastWidgetPressed(ui)) {
				// The offset is decided here and stays put for the rest of the drag
				spritesheetDrag = true;
				spriteRelPos = cell;
			}
			if (spritesheetDrag)
			{
				// Dragging only resizes, growing from the anchor cell towards the cursor
				spriteSize = {
					cell.x > spriteRelPos.x ? cell.x - spriteRelPos.x + grid : grid,
					cell.y > spriteRelPos.y ? cell.y - spriteRelPos.y + grid : grid,
				};

				if (UI_IsMouseRelease(ui)) {
					spritesheetDrag = false;
				}
			}

			// The outline goes into a draw list of its own, pushed after UI_Image popped
			// the one binding the texture. Sibling draw lists are drawn in push order,
			// so this one lands on top of the image instead of under it.
			UI_PushImageViewDrawList(ui, sheet.view);
			UI_PushColor(ui, ui.style.accentColor);
			UI_AddBorder(ui, UI_ImageViewToScreen(sheet.view, Float2(spriteRelPos)), sheet.view.zoom * Float2(spriteSize), 1);
			UI_PopColor(ui);
			UI_PopDrawList(ui);
		}
	}
	else
	{
		UI_Label(ui, "Select a texture.");
	}

	UI_EndWindow(ui);
}

static void EditorUpdateUI_Property(const ReflexMember &member, void *data)
{
	if (member.ops && member.ops->edit) {
		member.ops->edit(member, (byte*)data + member.offset);
	}
}

static void EditorUpdateUI_InspectorProperties(const char *scriptName, const ReflexMember *members, u32 memberCount, void *base)
{
	UI &ui = GetEngine().ui;

	UI_SeparatorLabel(ui, scriptName);

	for (u32 i = 0; i < memberCount; ++i)
	{
		const ReflexMember &member = members[i];

		EditorUpdateUI_Property(member, base);
	}
}

// Rebuilds what a component derives from a property, which editing the field cannot do
static void EditorComponentPropertyChanged(Engine &engine, ID entityId, ComponentType componentType, const ReflexMember &member)
{
	if ( componentType == ComponentType_Model && StrEq(member.name, "geometryType") )
	{
		ModelComponent &model = GetModel(engine.scene, entityId);
		SetModelGeometryType(engine, model, model.geometryType);
	}
}

static void EditorUpdateUI_Component(Engine &engine, ID entityId, ComponentType componentType)
{
	UI &ui = engine.ui;

	UI_SeparatorLabel(ui, "%s", ComponentNames[componentType]);

	// Automatic UI powered by reflex
	const ReflexStruct *type = ComponentReflexStruct(componentType);

	if ( type )
	{
		byte *component = (byte*)GetComponentSlot(engine.scene, entityId, componentType);

		for (u32 i = 0; i < type->memberCount; ++i)
		{
			const ReflexMember &member = type->members[i];
			if ( member.ops->edit && member.ops->edit(member, component + member.offset) ) {
				EditorComponentPropertyChanged(engine, entityId, componentType, member);
			}
		}
	}
	else
	{
		UI_Text(ui, "Properties", "<not reflected>");
	}

	// What a component offers besides its properties
	switch (componentType)
	{
		case ComponentType_Model:
		{
			const ModelComponent &model = GetModel(engine.scene, entityId);
			if ( model.materialId && UI_Button(ui, "Go to material") ) {
				EditorSelectMaterial(model.materialId);
			}
			break;
		}

		case ComponentType_Sprite:
		{
			const ID spriteId = EntitySpriteId(engine.scene, entityId);
			if ( spriteId && UI_Button(ui, "Go to sprite") ) {
				EditorSelectSprite(spriteId);
			}
			break;
		}

		case ComponentType_Particles:
		{
			// A removed effect leaves the ID reading as false, so the same test
			// covers "never assigned" and "the effect went away"
			const ParticlesComponent &particles = GetParticles(engine.scene, entityId);
			if ( particles.effectId && UI_Button(ui, "Play") ) {
				PlayParticles(engine.scene, entityId);
			}
			if ( particles.effectId && UI_Button(ui, "Go to effect") ) {
				EditorSelectParticleEffect(particles.effectId);
			}
			break;
		}

		default:;
	}
}

static void EditorUpdateUI_ScriptComponent(Engine &engine, ID entityId)
{
	UI &ui = engine.ui;

	ScriptComponent &component = GetScript(engine.scene, entityId);

	if ( component.structIndex != NULL_SCRIPT )
	{
		const Script &script = GetScriptAt(component.structIndex);
		EditorUpdateUI_InspectorProperties(component.name, script.reflexStruct->members, script.reflexStruct->memberCount, component.data);
		return;
	}

	UI_SeparatorLabel(ui, "Script");

	// No name means the component was added but never assigned. A name
	// with no index is a script that a reload took away, and dropping
	// another one here replaces it.
	UI_Text(ui, "Script", component.name ? component.name : "<drag here>");
	if ( UI_DragAndDropTarget(ui, "Script") )
	{
		const Script &script = *(Script*)UI_DragAndDropPayload(ui).ptr;
		SetScript(engine, component, ScriptName(script));
	}

	if ( component.name ) {
		UI_Text(ui, "Status", "<not registered>");
	}
}

static ID EditorUpdateUI_RoomWidget(ID &roomId)
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	EditorInspector &inspector = editor.inspector;
	EditorContext &context = editor.context;

	// Removed rooms keep their slot until compacted
	const Scene &scene = engine.scene;
	const char *roomNames[MAX_ROOMS + 1] = { "None" };
	ID roomIds[MAX_ROOMS + 1] = {};
	u32 roomItemCount = 1;
	u32 roomIndex = 0;
	for (u32 i = 0; i < scene.roomCount; ++i)
	{
		const Room &room = scene.rooms[i];
		if ( !room.id ) { continue; }
		if ( room.id == roomId ) { roomIndex = roomItemCount; }
		roomIds[roomItemCount] = room.id;
		roomNames[roomItemCount++] = room.name;
	}
	UI_Combo(ui, "Room", roomNames, roomItemCount, &roomIndex);
	return roomIds[roomIndex];
}

static ID EditorUpdateUI_LayerWidget(ID layerId, ID roomId)
{
	UI &ui = GetEngine().ui;

	const char *layerNames[MAX_LAYERS + 2] = { "None" };
	ID layerIds[MAX_LAYERS + 2] = {};
	u32 layerItemCount = 1;
	u32 layerItem = 0;

	if ( roomId )
	{
		const Room &room = GetRoom(roomId);
		for (u32 i = 0; i < ARRAY_COUNT(room.layers); ++i)
		{
			const Layer &layer = room.layers[i];
			if ( !layer.initialized ) { continue; }
			if ( layer.id == layerId ) { layerItem = layerItemCount; }
			layerIds[layerItemCount] = layer.id;
			layerNames[layerItemCount++] = layer.name;
		}
	}

	// The layer of a global entity is in no room of its own to be listed from
	if ( layerItem == 0 && Valid(layerId) )
	{
		layerItem = layerItemCount;
		layerIds[layerItemCount] = layerId;
		layerNames[layerItemCount++] = GetLayer(layerId).name;
	}

	UI_Combo(ui, "Layer", layerNames, layerItemCount, &layerItem);
	return layerIds[layerItem];
}

static void EditorUpdateUI_InspectorScene(Scene &scene)
{
	Engine &engine = GetEngine();
	UI &ui = engine.ui;
	UI_Text(ui, "Rooms", "%u", scene.roomCount);
	UI_Text(ui, "Entities", "%u", scene.entityCount);
	UI_Text(ui, "Sprites", "%u", scene.spriteCount);

	const ReflexEnum *projectionEnum = ReflexGetEnum(ReflexID_ProjectionType);
	const char *projectionNames[ProjectionTypeCount];
	for (u32 i = 0; i < ProjectionTypeCount; ++i) {
		projectionNames[i] = projectionEnum->enumerators[i].name;
	}
	UI_Combo(ui, "Projection", projectionNames, ProjectionTypeCount, (u32*)&scene.projectionType);

	static float4 ambientToEdit = {};
	static bool ambientPickerOpen = false;

	if ( UI_ColorButton(ui, "Ambient", Float4(scene.ambientLight, 1.0f)) )
	{
		ambientToEdit = Float4(scene.ambientLight, 1.0f);
		ambientPickerOpen = true;
	}

	if ( ambientPickerOpen )
	{
		UI_ColorPicker(ui, &ambientToEdit, &ambientPickerOpen);
		scene.ambientLight = ambientToEdit.xyz;
	}

	scene.defaultRoomId = EditorUpdateUI_RoomWidget(scene.defaultRoomId);
}

static void EditorUpdateUI_InspectorRoom(Room &room)
{
	Engine &engine = GetEngine();
	UI &ui = engine.ui;

	UI_SeparatorLabel(ui, "Room");

	static char name[64];
	StrCopy(name, room.name);
	UI_InputText(ui, "room#Name", name, ARRAY_COUNT(name));
	room.name = InternString(name);

	UI_Text(ui, "Pos", "%d, %d", room.pos.x, room.pos.y);
	UI_Text(ui, "Size", "%u, %u", room.size.x, room.size.y);
	UI_Text(ui, "Layers", "%u", room.layerCount);
}

static void EditorUpdateUI_InspectorLayer(Layer &layer)
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	EditorInspector &inspector = editor.inspector;

	UI_SeparatorLabel(ui, "Layer");

	static char name[64];
	StrCopy(name, layer.name);
	UI_InputText(ui, "layer#Name", name, ARRAY_COUNT(name));
	layer.name = InternString(name);

	UI_Text(ui, "ID", "%u", layer.id.slot);

	UI_Text(ui, "Pos", "%d, %d", layer.pos.x, layer.pos.y);
	UI_Text(ui, "Size", "%u, %u", layer.size.x, layer.size.y);
	UI_Text(ui, "Base", "%s", layer.isBase ? "yes" : "no"); // Set on creation, not editable here
	UI_Checkbox(ui, "Visible", &layer.visible);
	if ( UI_Checkbox(ui, "Collider", &layer.isCollider) ) {
		UpdateRoomBounds(GetLayerRoom(layer));
	}
	if ( UI_Checkbox(ui, "Background", &layer.isBackground) ) {
		UpdateLayerTransforms(GetLayerRoom(layer));
	}
	if ( !layer.isBackground && UI_InputFloat(ui, "Depth", &layer.depth) ) {
		layer.depth = Clamp(layer.depth, LAYER_DEPTH_FAR, LAYER_DEPTH_NEAR);
		UpdateLayerTransforms(GetLayerRoom(layer));
	}
}

static void EditorUpdateUI_Inspector()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	EditorInspector &inspector = editor.inspector;
	EditorContext &context = editor.context;

	constexpr uint2 size = {250, 500};
	constexpr float2 displacement = {-10, 50};
	UI_SetNextWindowDefaultSize(ui, size);
	UI_SetNextWindowDefaultDisplacement(ui, displacement);
	UI_SetNextWindowAnchor(ui, {1, 0});

	UI_BeginWindow(ui, "Inspector", &editor.showInspector);

	UI_SeparatorLabel(ui, "%s", EditorSelectedTypeName[inspector.selected.type]);

	if (inspector.selected.file &&
		inspector.selected.type >= EditorSelectedType_FileBegin &&
		inspector.selected.type <= EditorSelectedType_FileEnd)
	{
		const char *filename = inspector.selected.file->filename;
		FilePath filepath = MakePath(AssetDir, filename);

		u64 fileSize = 0;
		GetFileSize(filepath.str, fileSize, false);

		UI_Text(ui, "File", "%s", filename);
		UI_Text(ui, "Size", "%llu KB", fileSize / 1024);

		if (inspector.selected.type == EditorSelectedType_FileImage)
		{
			UI_SeparatorLabel(ui, "Image");

			const Texture &texture = GetTexture(inspector.tmpTextureId);
			const Image image = GetTextureImage(engine.gfx, inspector.tmpTextureId, engine.gfx.grayImage);
			UI_Image(ui, image, float2{(f32)texture.size.x, (f32)texture.size.y}, UIWidgetFlag_Expand | UIWidgetFlag_Centered);

			if ( UI_Button(ui, "Import texture") )
			{
				const Texture textureDesc = {
					.name = NameFromFilename(filename),
					.filename = filename,
					.mipmap = true,
				};
				ID textureId = GetOrCreateTexture(engine.gfx, textureDesc);

				EditorSelectTexture(textureId);
			}
		}
		else if (inspector.selected.type == EditorSelectedType_FileSound)
		{
			UI_SeparatorLabel(ui, "Sound");

			if (inspector.tmpSoundId)
			{
				if (UI_Button(ui, "Play")) {
					inspector.voiceHandle = PlaySound(engine.audio, inspector.tmpSoundId);
				}
				if (UI_Button(ui, "Stop")) {
					StopSound(inspector.voiceHandle);
					inspector.voiceHandle = INVALID_VOICE_HANDLE;
				}
			}
		}
		else if (inspector.selected.type == EditorSelectedType_FileMusic)
		{
			UI_SeparatorLabel(ui, "Music");

			if (inspector.tmpMusicId)
			{
				if (UI_Button(ui, "Play")) {
					MusicPlay(engine.audio, inspector.tmpMusicId);
				}
				if (UI_Button(ui, "Stop")) {
					MusicStop(engine.audio);
				}
			}
		}
		else if (inspector.selected.type == EditorSelectedType_FileUnknown)
		{
			// Nothing to do
		}
	}
	else
	{
		if (inspector.selected.type == EditorSelectedType_Scene)
		{
			EditorUpdateUI_InspectorScene(engine.scene);
		}
		else if (inspector.selected.type == EditorSelectedType_Room)
		{
			EditorUpdateUI_InspectorScene(engine.scene);
			if ( Room *room = EditorGetContextRoom() ) {
				EditorUpdateUI_InspectorRoom(*room);
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Layer)
		{
			EditorUpdateUI_InspectorScene(engine.scene);
			Room *room = EditorGetContextRoom();
			Layer *layer = EditorGetContextLayer();
			if ( room && layer ) {
				EditorUpdateUI_InspectorRoom(*room);
				EditorUpdateUI_InspectorLayer(*layer);
			}
		}
		else if(inspector.selected.type == EditorSelectedType_Entity)
		{
			// The ID goes invalid the moment the entity is removed, so this can be a
			// stale selection even though the element survives until CompactEntities
			if (inspector.selected.id)
			{
				Entity &entity = GetEntity(inspector.selected.id);

				static char name[64];
				StrCopy(name, entity.name);
				UI_InputText(ui, "Name", name, ARRAY_COUNT(name));
				entity.name = InternString(name);

				float3 entityPos = entity.position;
				if (UI_InputFloat3(ui, "Pos", &entityPos)) {
					EntitySetPosition(entity, entityPos);
				}
				UI_InputFloat(ui, "Scale", &entity.scale);
				UI_Checkbox(ui, "Visible", &entity.visible);

				const ID roomId = EditorUpdateUI_RoomWidget(entity.roomId);
				if ( roomId != entity.roomId )
				{
					entity.roomId = roomId;
					entity.layerId = FitLayerToRoom(entity.layerId, roomId);
				}
				entity.layerId = EditorUpdateUI_LayerWidget(entity.layerId, entity.roomId);

				for (u32 type = 0; type < ComponentType_Count; ++type)
				{
					const ComponentFlags bit = 1 << type;

					if ( !HasComponents(engine.scene, inspector.selected.id, bit) ) {
						continue;
					}

					if ( type == ComponentType_Script ) {
						EditorUpdateUI_ScriptComponent(engine, inspector.selected.id);
					} else {
						EditorUpdateUI_Component(engine, inspector.selected.id, (ComponentType)type);
					}

					if (UI_Button(ui, "Remove"))
					{
						RemoveComponent(engine, inspector.selected.id, (ComponentType)type);
					}
				}

				const char *availableNames[ComponentType_Count];
				ComponentType availableTypes[ComponentType_Count];
				u32 availableCount = 0;
				for (u32 i = 0; i < ComponentType_Count; ++i)
				{
					const ComponentFlags bit = 1 << i;

					if ( !HasComponents(engine.scene, inspector.selected.id, bit) )
					{
						availableNames[availableCount] = ComponentNames[i];
						availableTypes[availableCount] = (ComponentType)i;
						availableCount++;
					}
				}

				if ( availableCount > 0 )
				{
					UI_SeparatorLabel(ui, "Add component");

					static u32 componentEnum = 0;
					componentEnum = Min(componentEnum, availableCount - 1);
					UI_Combo(ui, "Component", availableNames, availableCount, &componentEnum);

					if ( UI_Button(ui, "Add") )
					{
						AddComponent(engine, inspector.selected.id, availableTypes[componentEnum]);
					}
				}
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Material)
		{
			if (inspector.selected.id)
			{
				Material &desc = GetMaterial(inspector.selected.id);

				static char name[64];
				StrCopy(name, desc.name);
				UI_InputText(ui, "Name", name, ARRAY_COUNT(name));
				desc.name = InternString(name);

				// Resolved into a pipeline index on creation, so it is not editable here
				UI_Text(ui, "Pipeline", "%s", desc.pipelineName ? desc.pipelineName : "");

				if (UI_InputFloat(ui, "UV scale", &desc.uvScale)) {
					ResolveMaterial(engine.gfx, desc);
				}

				UI_SeparatorLabel(ui, "Texture");

				// A material outlives the texture it names, and drawing it pink is the point,
				// so the row reads as empty rather than resolving one
				const Texture *texture = desc.textureId ? &GetTexture(desc.textureId) : nullptr;
				UI_Text(ui, "Name", "%s", texture ? texture->name : "<none>");
				if ( UI_DragAndDropTarget(ui, ReflexGetTypeName(ReflexID_Texture)) )
				{
					const ID droppedId = { UI_DragAndDropPayload(ui).uvalue };
					if ( droppedId ) {
						desc.textureId = droppedId;
						engine.gfx.shouldUpdateMaterialBindGroups = true; // albedo is bound there
					}
				}

				const Image image = GetTextureImage(engine.gfx, desc.textureId, engine.gfx.grayImage);
				UI_Image(ui, image, float2{32, 32}, UIWidgetFlag_Expand | UIWidgetFlag_Centered);

				if (texture && UI_Button(ui, "Go to texture"))
				{
					EditorSelectTexture(desc.textureId);
				}
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Texture)
		{
			if (inspector.selected.id)
			{
				const Texture &texture = GetTexture(inspector.selected.id);
				UI_Text(ui, "Name", "%s", texture.name);
				UI_Text(ui, "Size", "%u x %u", texture.size.x, texture.size.y);

				const Image image = GetTextureImage(engine.gfx, inspector.selected.id, engine.gfx.grayImage);
				UI_Image(ui, image, float2{(f32)texture.size.x, (f32)texture.size.y}, UIWidgetFlag_Expand | UIWidgetFlag_Centered);

				UI_SeparatorLabel(ui, "Sprite");
				UI_BeginLayout(ui, UILayout_Horizontal);
				if (UI_Button(ui, "Sprite sheet..."))
				{
					editor.spriteSheet.textureId = inspector.selected.id;
					editor.showSpriteSheet = true;
				}
				UI_EndLayout(ui);
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Font)
		{
			if (inspector.selected.id)
			{
				Font &font = GetFont(inspector.selected.id);

				if ( font.flags & AssetFlag_Builtin )
				{
					// Rebuilt from DefaultFontDesc on every start and never saved, so edits would not last
					UI_Text(ui, "Name", "%s (builtin)", font.name);
					UI_Text(ui, "File", "%s", font.filename);
					UI_Text(ui, "Em size", "%.1f", font.emSize);
					UI_Text(ui, "Crisp", "%s", font.crisp ? "yes" : "no");
				}
				else
				{
					static char name[64];
					StrCopy(name, font.name);
					UI_InputText(ui, "Name", name, ARRAY_COUNT(name));
					font.name = InternString(name);

					UI_Text(ui, "File", "%s", font.filename ? font.filename : "");

					bool changed = false;

					f32 emSize = font.emSize;
					if ( UI_InputFloat(ui, "Em size", &emSize, 1.0f) ) {
						font.emSize = Max(emSize, 1.0f);
						changed = true;
					}

					bool crisp = font.crisp != 0;
					if ( UI_Checkbox(ui, "Crisp", &crisp) ) {
						font.crisp = crisp ? 1 : 0;
						changed = true;
					}

					static const char *charsetNames[] = { "Ascii", "Latin-1" };
					u32 charset = font.charset;
					UI_Combo(ui, "Charset", charsetNames, ARRAY_COUNT(charsetNames), &charset);
					if ( charset != font.charset ) {
						font.charset = (u8)charset;
						changed = true;
					}

					if ( changed ) {
						engine.gfx.shouldBakeFontAtlas = true;
					}
				}

				UI_Text(ui, "Glyphs", "%u", font.face.glyphCount);
				if ( font.face.glyphCount == 0 ) {
					UI_Text(ui, "", "Not baked: the scene has fonts of its own, or its file could not be read");
				}

				UI_SeparatorLabel(ui, "Atlas (shared by every font)");
				const FontAtlas &atlas = engine.gfx.fontAtlas;
				const Image atlasImage = atlas.image ? atlas.image : engine.gfx.grayImage;
				UI_Image(ui, atlasImage, float2{(f32)atlas.size.x, (f32)atlas.size.y}, UIWidgetFlag_Expand | UIWidgetFlag_Centered);
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Sound)
		{
			if (inspector.selected.id)
			{
				if (UI_Button(ui, "Play")) {
					inspector.voiceHandle = PlaySound(engine.audio, inspector.selected.id);
				}
				if (UI_Button(ui, "Stop")) {
					StopSound(inspector.voiceHandle);
					inspector.voiceHandle = INVALID_VOICE_HANDLE;
				}
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Music)
		{
			if (inspector.selected.id)
			{
				if (UI_Button(ui, "Play")) {
					MusicPlay(engine.audio, inspector.selected.id);
				}
				if (UI_Button(ui, "Stop")) {
					MusicStop(engine.audio);
				}
			}
		}
		else if (inspector.selected.type == EditorSelectedType_Sprite)
		{
			if (inspector.selected.id)
			{
				Sprite &sprite = GetSprite(inspector.selected.id);

				static char name[64];
				StrCopy(name, sprite.name);
				UI_InputText(ui, "Name", name, ARRAY_COUNT(name));
				sprite.name = InternString(name);

				if (sprite.textureId)
				{
					const Texture &texture = GetTexture(sprite.textureId);

					// Animation
					f32 xoff = 0.0f;
					if ( sprite.frameCount > 0  && sprite.fps > 0 )
					{
						static f32 accumSeconds = 0.0f;
						accumSeconds += engine.time.deltaSeconds;
						const f32 frameSeconds = 1.0f / sprite.fps;
						u32 frameIndex = (u32)( accumSeconds / frameSeconds );
						if ( frameIndex >= sprite.frameCount ) {
							accumSeconds = 0.0f;
							frameIndex = 0;
						}
						xoff = frameIndex * (f32)sprite.size.x / texture.size.x;
					}

					const float4 uvRect = {
						.xy = Float2(sprite.pos)/Float2(texture.size) + float2{xoff, 0.0f},
						.zw = Float2(sprite.size)/Float2(texture.size),
					};
					UI_Text(ui, "Texture", texture.name);
					if ( UI_DragAndDropTarget(ui, ReflexGetTypeName(ReflexID_Texture)) )
					{
						ID droppedId = { UI_DragAndDropPayload(ui).uvalue };
						if ( droppedId ) {
							sprite.textureId = droppedId;
						}
					}
					UI_Image(ui, texture.image, float2{(f32)sprite.size.x, (f32)sprite.size.y}, UIWidgetFlag_Expand | UIWidgetFlag_Centered, uvRect);
				}

				int2 pos  = { (i32)sprite.pos.x,  (i32)sprite.pos.y  };
				int2 size = { (i32)sprite.size.x, (i32)sprite.size.y };
				i32 frameCount = (i32)sprite.frameCount;
				i32 fps        = (i32)sprite.fps;
				bool loop      = sprite.loop != 0;

				const uint2 oldPos  = sprite.pos;
				const uint2 oldSize = sprite.size;
				const u32   oldFrameCount     = sprite.frameCount;
				const u32   oldFps            = sprite.fps;

				UI_InputInt2(ui, "Pos",  &pos);
				UI_InputInt2(ui, "Size", &size);
				UI_InputInt(ui, "Frame Count", &frameCount);
				UI_InputInt(ui, "FPS",         &fps);
				UI_Checkbox(ui, "Loop",        &loop);
				UI_InputInt2(ui, "Origin", &sprite.origin);

				sprite.pos  = { (u32)Max(0, pos.x),  (u32)Max(0, pos.y)  };
				sprite.size = { (u32)Max(0, size.x), (u32)Max(0, size.y) };
				sprite.frameCount     = (u32)Max(0, frameCount);
				sprite.fps            = (u32)Max(0, fps);
				sprite.loop           = loop ? 1 : 0;

				ResolveSprite(engine.gfx, sprite);
			}
		}
		else if (inspector.selected.type == EditorSelectedType_ParticleEffect)
		{
			if (inspector.selected.id)
			{
				ParticleEffect &effect = GetParticleEffect(inspector.selected.id);

				static char name[64];
				StrCopy(name, effect.name);
				UI_InputText(ui, "Name", name, ARRAY_COUNT(name));
				effect.name = InternString(name);

				const ReflexStruct &type = *ReflexGetStruct(ReflexID_ParticleEffect);
				for (u32 i = 0; i < type.memberCount; ++i)
				{
					const ReflexMember &member = type.members[i];
					if ( StrEq(member.name, "id") || StrEq(member.name, "name") ) { continue; }
					EditorUpdateUI_Property(member, &effect);
				}

				ResolveParticleEffect(effect);
			}
		}
	}

	UI_EndWindow(ui);
}

#if USE_PROFILE
// Meter fill by weight of the node in the frame, so the expensive rows stand out
constexpr float4 UiColorProfileCold = { 0.10, 0.30, 0.60, 1.0 };
constexpr float4 UiColorProfileWarm = { 0.70, 0.50, 0.10, 1.0 };
constexpr float4 UiColorProfileHot  = { 0.70, 0.20, 0.15, 1.0 };

// Position of a timestamp within the frame, from 0 (frame begin) to 1 (frame end)
static f32 ProfileNormalizedTime(ProfileTime time, ProfileTime frameBegin, ProfileTime frameTicks)
{
	const f32 res = ( frameTicks > 0 && time > frameBegin ) ? (f32)( time - frameBegin ) / (f32)frameTicks : 0.0f;
	return res;
}

// One row of the profiler tree: the node name on the left, and on the right a bar
// spanning the slice of the frame the node was running, so the column reads as a
// flame graph from top to bottom.
static bool UI_ProfilerTreeNode(UI &ui, bool *isOpen, u32 depth, bool hasChildren, const char *nodeName, f32 start, f32 end, f32 millis, f32 pct)
{
	void *ctx = (void*)isOpen;
	u32 flags = hasChildren ? UITreeNodeFlag_None : UITreeNodeFlag_Leaf;
	UI_TableNextRow(ui);
	UI_TableNextColumn(ui);
	UI_MoveCursorRight(ui, (f32)depth * UI_GetIndentWidth(ui, UI_StyleSpacing));
	UI_TreeNode(ui, nodeName, ctx, isOpen, flags);
	UI_TableNextColumn(ui);

	const float4 track = UI_GetElemColor(ui, UIElementMeter).base;
	const float4 heat = pct > 50.0f ? UiColorProfileHot : ( pct > 20.0f ? UiColorProfileWarm : UiColorProfileCold );
	UI_PushElemColor(ui, UIElementMeter, { track, heat, heat, track });
	UI_MeterRange(ui, start, end, "%.3f ms (%.2f %%)", millis, pct);
	UI_PopElemColor(ui, UIElementMeter);

	return *isOpen;
}

// Draws the node tree of a profiled frame (either a CPU thread or the GPU) as a table of rows
static void UI_ProfilerFrame(UI &ui, const char *frameName, const ProfileNode *nodes, u32 nodeCount, ProfileTime frameBegin, ProfileTime frameEnd)
{
	const ProfileTime frameTicks = frameEnd - frameBegin;
	const f32 frameMillis = 1000.0f * SecondsFromTicks(frameTicks);

	UI_BeginTable(ui, frameName, 2);
	UI_TableSetupColumn(ui, "Name", UITableColumnSizing_Stretch, 0.35f);
	UI_TableSetupColumn(ui, "Time", UITableColumnSizing_Stretch, 0.65f);

	bool isFrameOpen = true;
	if ( UI_ProfilerTreeNode(ui, &isFrameOpen, 0, true, "Frame", 0.0f, 1.0f, frameMillis, 100.0f) )
	{
		bool hasChildren[MAX_PROFILE_NODES] = {};
		for (u32 i = 0; i < nodeCount; ++i) {
			const ProfileNode *node = &nodes[i];
			if (node->parentIndex != PROFILE_NODE_NONE) {
				hasChildren[node->parentIndex] = true;
			}
		}

		bool isOpen[MAX_PROFILE_NODES] = {};
		u16 depth[MAX_PROFILE_NODES] = {};

		for (u32 i = 0; i < nodeCount; ++i)
		{
			const ProfileNode *node = &nodes[i];

			depth[i] = node->parentIndex == PROFILE_NODE_NONE ? 1 : depth[node->parentIndex] + 1;

			if (node->parentIndex == PROFILE_NODE_NONE || isOpen[node->parentIndex])
			{
				const char *name = ProfileGetName(node->nameId);
				const f32 millis = 1000.0f * SecondsFromTicks(node->end - node->begin);
				const f32 pct = frameMillis > 0.0f ? 100.0f * millis / frameMillis : 0.0f;
				const f32 start = ProfileNormalizedTime(node->begin, frameBegin, frameTicks);
				const f32 end = ProfileNormalizedTime(node->end, frameBegin, frameTicks);
				UI_ProfilerTreeNode(ui, &isOpen[i], depth[i], hasChildren[i], name, start, end, millis, pct);
			}
		}
	}

	UI_EndTable(ui);
}

static void EditorUpdateUI_Profiler()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	const Graphics &gfx = engine.gfx;
	EditorInspector &inspector = editor.inspector;
	EditorContext &context = editor.context;

	constexpr uint2 size = {500, 500};
	UI_SetNextWindowDefaultSize(ui, size);
	UI_SetNextWindowAnchor(ui, {0.5, 0.5});

	UI_BeginWindow(ui, "Profiler", &editor.showProfiler);

	const ProfileFrame frame = ProfileGetFrame(0);
	const f32 frameMillis = 1000.0f*SecondsFromTicks(frame.end - frame.begin);

	if ( UI_Section(ui, "Frame time") )
	{
		f32 samples[MAX_PROFILE_FRAMES];
		f32 sum = 0.0f;
		f32 minMillis = F32_MAX;
		f32 maxMillis = F32_MIN;
		for (u32 i = 0; i < MAX_PROFILE_FRAMES; ++i)
		{
			samples[i] = editor.frameMillis[(editor.frameMillisIndex + i) % MAX_PROFILE_FRAMES];
			sum += samples[i];
			minMillis = Min(minMillis, samples[i]);
			maxMillis = Max(maxMillis, samples[i]);
		}
		const f32 average = sum / MAX_PROFILE_FRAMES;

		f32 variance = 0.0f;
		u32 hitchCount = 0;
		for (u32 i = 0; i < MAX_PROFILE_FRAMES; ++i)
		{
			variance += (samples[i] - average) * (samples[i] - average);
			hitchCount += samples[i] > 1.5f * average ? 1 : 0;
		}
		const f32 deviation = Sqrt(variance / MAX_PROFILE_FRAMES);

		UI_Histogram(ui, samples, MAX_PROFILE_FRAMES, 2.0f * average);
		UI_Text(ui, "Average", "%.3f ms (%.1f fps)", average, 1000.0f / average);
		UI_Text(ui, "Min / max", "%.3f / %.3f ms", minMillis, maxMillis);
		UI_Text(ui, "Deviation", "%.3f ms", deviation);
		UI_Text(ui, "Hitches", "%u over 1.5x average", hitchCount);
	}

	const char *threadNames[MAX_PROFILE_THREADS] = {};
	u32 threadNameCount = 0;

	const u32 threadCount = ProfileGetThreadCount();
	for (u32 t = 0; t < threadCount; ++t)
	{
		if (ProfileGetThreadFrameCount(t) > 0)
		{
			const char *threadName = ProfileGetThreadName(t);
			bool threadProcessed = false;
			for ( u32 i = 0; i < threadNameCount; ++i ) {
				if ( StrEq(threadName, threadNames[i]) ) {
					threadProcessed = true;
					break;
				}
			}
			if ( threadProcessed ) {
				continue;
			}
			threadNames[threadNameCount++] = threadName;

			const ProfileFrame frame = ProfileGetThreadFrame(t, 0); // by-value snapshot

			if (UI_Section(ui, threadName))
			{
				UI_ProfilerFrame(ui, threadName, frame.nodes, frame.nodeCount, frame.begin, frame.end);

				UI_Text(ui, "Dropped events", "%u", frame.droppedEventCount);
			}
		}
	}

#if USE_PROFILE_GPU
	// The GPU timeline lags MAX_FRAMES_IN_FLIGHT frames behind the CPU one, and its clock is
	// unrelated to the CPU one, so only durations are comparable between both timelines.
	if (ProfileGpuGetFrameCount() > 0)
	{
		const ProfileGpuFrame gpuFrame = ProfileGpuGetFrame(0);

		if (UI_Section(ui, "GPU"))
		{
			UI_ProfilerFrame(ui, "GPU", gpuFrame.nodes, gpuFrame.nodeCount, gpuFrame.begin, gpuFrame.end);

			UI_Text(ui, "Dropped events", "%u", gpuFrame.droppedEventCount);
		}
	}
#endif // USE_PROFILE_GPU

	if ( UI_Section(ui, "Memory") )
	{
		UI_BeginLayout(ui, UILayout_Horizontal);
		const char *unitsStrArray[] = { "B", "KB", "MB" };
		const u32 unitsSizeArray[] = { 1, KB(1), MB(1) };
		static u32 units = 0;
		for (u32 i = 0; i < ARRAY_COUNT(unitsStrArray); ++i) {
			if ( UI_Radio(ui, unitsStrArray[i], units == i) ) {
				units = i;
			}
		}
		UI_EndLayout(ui);

		const char *unitsStr = unitsStrArray[units];
		const u32 unitsSize = unitsSizeArray[units];
		UI_Text(ui, "Global Arena", "%u / %u %s", GlobalArena.used / unitsSize, GlobalArena.size / unitsSize, unitsStr);
		UI_Text(ui, "Frame Arena", "%u / %u %s", FrameArena.used / unitsSize, FrameArena.size / unitsSize, unitsStr);
		UI_Text(ui, "String Arena", "%u / %u %s", StringArena.used / unitsSize, StringArena.size / unitsSize, unitsStr);
		UI_Text(ui, "Data Arena", "%u / %u %s", DataArena.used / unitsSize, DataArena.size / unitsSize, unitsStr);
		const Arena &scriptArena = engine.scriptData.arena;
		UI_Text(ui, "Script Arena", "%u / %u %s", scriptArena.used / unitsSize, scriptArena.size / unitsSize, unitsStr);
	}

	UI_EndWindow(ui);
}
#endif // USE_PROFILE

static void EditorUpdateUI_About()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;

	UI_SetNextWindowModal(ui);
	UI_SetNextWindowAnchor(ui, {0.5, 0.5});
	UI_SetNextWindowSize(ui, uint2{ 512, 350 });
	UI_SetNextWindowDefaultDisplacement(ui, {0, 0});

	UI_BeginWindow(ui, "About", nullptr, UIWindowFlag_Border | UIWindowFlag_Background);

	UI_RaiseWindow(ui);
	UI_FocusWindow(ui);

	UI_Label(ui, "");
	UI_Image(ui, editor.iluLogo, float2{256, 256}, UIWidgetFlag_Centered);
	UI_Label(ui, "                          ILU engine");
	UI_Label(ui, "                     (by Jesus Diaz Garcia)");

	UI_EndWindow(ui);

	static bool wasShown = false;
	if ( ( UI_IsMousePressWithAnyButton(ui) || KeyPress(ui.input.keyboard, K_ESCAPE) ) && wasShown ) {
		editor.showAbout = false;
	}
	wasShown = editor.showAbout;
}

static ID EditorSpawnEntityAtMouse(ID spriteId)
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();

	if ( !EditorMode2D() )
	{
		LOG(Debug, "Drag and Drop not implemented in 3D mode.\n");
		return {};
	}

	const Mouse &mouse = GetWindow().mouse;
	const Camera &camera = editor.camera[ProjectionOrthographic];
	const float2 worldPos = Floor(GetWorld2DCoord(engine, camera, mouse.pos));
	//LOG(Info, "World x: %f, y: %f\n", worldPos.x, worldPos.y);

	const EntityDesc entityDesc = {
		.name = InternString("entity"),
		.roomId = FindRoomAt(engine.scene, worldPos),
		.pos = Float3(worldPos, 0.0),
		.scale = 1.0f,
	};

	const ID entityId = CreateEntity(engine, entityDesc);
	AddComponent(engine, entityId, ComponentType_Sprite);
	if ( HasComponents(engine.scene, entityId, Component_Sprite) )
	{
		SpriteComponent &sprite = *(SpriteComponent*)GetComponentSlot(engine.scene, entityId, ComponentType_Sprite);
		sprite.spriteId = spriteId;
	}
	return entityId;
}

static ID EditorInstantiatePrefabAtMouse(ID prefabId)
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();

	if ( !EditorMode2D() )
	{
		LOG(Debug, "Drag and Drop not implemented in 3D mode.\n");
		return {};
	}

	const Mouse &mouse = GetWindow().mouse;
	const Camera &camera = editor.camera[ProjectionOrthographic];
	const float2 worldPos = Floor(GetWorld2DCoord(engine, camera, mouse.pos));
	const ID roomId = FindRoomAt(engine.scene, worldPos);

	return InstantiatePrefab(engine, prefabId, roomId, Float3(worldPos, 0.0));
}

static void EditorUpdateUI_DragAndDropLost()
{
	Engine &engine = GetEngine();
	UI &ui = engine.ui;

	if ( UI_DragAndDropTargetLost(ui, ReflexGetTypeName(ReflexID_Sprite)) )
	{
		const ID spriteId = { UI_DragAndDropPayload(ui).uvalue };
		if ( spriteId ) {
			EditorSpawnEntityAtMouse(spriteId);
		}
	}

	if ( UI_DragAndDropTargetLost(ui, ReflexGetTypeName(ReflexID_Prefab)) )
	{
		const ID prefabId = { UI_DragAndDropPayload(ui).uvalue };
		if ( prefabId ) {
			EditorInstantiatePrefabAtMouse(prefabId);
		}
	}

	if ( UI_DragAndDropTargetLost(ui, ReflexGetTypeName(ReflexID_Texture)) )
	{
		const ID textureId = { UI_DragAndDropPayload(ui).uvalue };
		if ( textureId )
		{
			const Texture &texture = GetTexture(textureId);
			const Sprite spriteDesc = {
				.name = InternString(texture.name),
				.textureId = textureId,
				.pos = { 0, 0 },
				.size = texture.size,
			};
			const ID spriteId = GetOrCreateSprite(engine, spriteDesc);
			if ( spriteId ) {
				EditorSpawnEntityAtMouse(spriteId);
			}
		}
	}

	if ( UI_DragAndDropTargetLost(ui, "FileNode") )
	{
		FileNode *node = (FileNode*) UI_DragAndDropPayload(ui).ptr;
		if (node->type == FileNodeType_Image)
		{
			//LOG(Info, "Image asset dropped: %s\n", node->filename);

			const char *basename = NameFromFilename(node->filename);

			const Texture textureDesc = {
				.name = basename,
				.filename = node->filename,
				.mipmap = true,
			};
			const ID textureId = GetOrCreateTexture(engine.gfx, textureDesc);

			const Sprite spriteDesc = {
				.name = basename,
				.textureId = textureId,
			};
			const ID spriteId = GetOrCreateSprite(engine, spriteDesc);

			EditorSpawnEntityAtMouse(spriteId);
		}
		else if (node->type == FileNodeType_Sound)
		{
			//LOG(Info, "Sound asset dropped: %s\n", node->filename);

			const char *soundName = NameFromFilename(node->filename);

			const Sound desc = {
				.name = soundName,
				.filename = node->filename,
				//.flags = AssetFlag_DontSave,
			};
			const ID soundId = GetOrCreateSound(engine.audio, desc);
		}
		else if (node->type == FileNodeType_Music)
		{
			//LOG(Info, "Music asset dropped: %s\n", node->filename);

			const char *modname = NameFromFilename(node->filename);

			const Music desc = {
				.name = modname,
				.filename = node->filename,
				//.flags = AssetFlag_DontSave,
			};
			const ID musicId = GetOrCreateMusic(engine.audio, desc);
		}
	}
}

static void EditorUpdateUI_ContextMenu()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;

	const float2 pos = Float2(ui.input.lastMouseClickPos);
	UI_SetNextWindowDisplacement(ui, pos);
	if ( UI_BeginMenu(ui, "Context", &editor.showContextMenu) )
	{
		const float2 worldPos = editor.contextMenuWorldPos;
		const ID roomId = FindRoomAt(engine.scene, worldPos);
		const Layer *baseLayer = roomId ? GetBaseLayer(GetRoom(roomId)) : nullptr;
		EditorAddEntityMenuItems(roomId, baseLayer ? baseLayer->id : NullID, worldPos);
		UI_EndMenu(ui);
	}
}

static void EditorUpdateUI_Settings()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;

	constexpr uint2 size = {300, 400};
	UI_SetNextWindowDefaultSize(ui, size);
	UI_SetNextWindowAnchor(ui, {0.5, 0.5});

	UI_BeginWindow(ui, "Settings", &editor.showSettings);

	if ( UI_Section(ui, "General") )
	{
		UI_Checkbox(ui, "Hot reload", &engine.settings.hotReload);
		UI_Checkbox(ui, "Emulate touches with the mouse", &engine.settings.emulateTouches);
	}
	if ( UI_Section(ui, "UI Colors") )
	{
		static float4 *colorToEdit = nullptr;

		UI_BeginLayout(ui, UILayout_Horizontal);
		UI_Label(ui, "Base    ");
		UI_Label(ui, "Hover");
		UI_EndLayout(ui);

		for ( u32 i = 0; i < UIElementCount; ++i )
		{
			float4 &base = ui.style.colors[i].base;
			float4 &hover = ui.style.colors[i].hovered;
			//const float4 active = ui.style.colors[i].active;
			//const float4 inactive = ui.style.colors[i].inactive;

			const float4 hbase = Lerp(base, UiColorWhite, 0.2);
			const float4 hhover = Lerp(hover, UiColorWhite, 0.2);

			UI_BeginLayout(ui, UILayout_Horizontal);

			UI_PushElemColor(ui, UIElementButton, {base, hbase});
			if ( UI_Button(ui, "        ") )
			{
				colorToEdit = &base;
			}
			UI_PopElemColor(ui, UIElementButton);

			UI_PushElemColor(ui, UIElementButton, {hover, hhover});
			if ( UI_Button(ui, "        ") )
			{
				colorToEdit = &hover;
			}
			UI_PopElemColor(ui, UIElementButton);

			UI_Label(ui, UIElementName[i]);
			UI_EndLayout(ui);
		}

		if ( colorToEdit )
		{
			bool isOpen = true;
			UI_ColorPicker(ui, colorToEdit, &isOpen);
			if ( !isOpen )
			{
				colorToEdit = nullptr;
			}
		}

		if ( UI_Button(ui, "Reset") ) {
			UI_ResetStyle(ui);
		}
	}

	UI_EndWindow(ui);
}

enum EditorFileDialogMode
{
	EditorFileDialog_LoadFile,
	EditorFileDialog_SaveFile,
	EditorFileDialogModeCount,
};
struct EditorFileDialogStrings
{
	const char *caption;
	const char *button;
};
static const EditorFileDialogStrings EditorFileDialogStringsArray[] = {
	{ .caption = "Load file", .button = "Load"},
	{ .caption = "Save file", .button = "Save"},
};
CT_ASSERT( ARRAY_COUNT(EditorFileDialogStringsArray) == EditorFileDialogModeCount );

static bool EditorFileDialog(EditorFileDialogMode mode, const char *directory, const char *extension, bool *isOpen, FilePath *filePath)
{
	Engine &engine = GetEngine();
	bool ret = false;

	UI &ui = engine.ui;

	static bool wasOpen = false;
	static char filename[MAX_PATH_LENGTH] = {};

	const bool justOpened = !wasOpen;
	if ( justOpened ) {
		StrCopy(filename, "");
	}

	const char *caption = EditorFileDialogStringsArray[mode].caption;
	const char *button = EditorFileDialogStringsArray[mode].button;

	UI_SetNextWindowModal(ui);
	UI_SetNextWindowDefaultSize(ui, {400, 300});
	UI_SetNextWindowAnchor(ui, {0.5, 0.5});
	UI_BeginWindow(ui, caption, isOpen);

	Dir dir;
	if ( OpenDir(dir, directory) )
	{
		DirEntry entry;
		while ( ReadDir(dir, entry) )
		{
			if ( HasFileExtension(entry.name, extension) )
			{
				if ( UI_Radio(ui, entry.name, StrEq(entry.name, filename)) )
				{
					StrCopy(filename, entry.name);
				}
			}
		}

		CloseDir(dir);
	}

	if ( mode == EditorFileDialog_SaveFile )
	{
		UI_InputText(ui, "File name", filename, ARRAY_COUNT(filename));
	}

	if ( UI_Button(ui, button) && !StrEq(filename, "") ) {
		*filePath = MakePath(directory, filename);
		*isOpen = false;
		ret = true;
	}

	if ( KeyPress(ui.input.keyboard, K_ESCAPE) ) {
		*isOpen = false;
	}

	UI_EndWindow(ui);

	wasOpen = *isOpen;

	return ret;
}

static void EditorUpdateUI()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	UI &ui = engine.ui;
	Graphics &gfx = engine.gfx;
	Scene &scene = engine.scene;

	EditorUpdateUI_MenuBar();
	EditorUpdateUI_ToolBar();

	if ( editor.showLoadScene )
	{
		static FilePath filePath = {};
		if ( EditorFileDialog(EditorFileDialog_LoadFile, AssetDir, "txt", &editor.showLoadScene, &filePath) )
		{
			EditorUnselectAll();
			EditorStop();
			SceneRequestLoadTxt(engine, filePath.str);
		}
	}

	static FilePath saveSceneFilepath = {};
	static bool saveScene = false;
	if ( editor.showSaveScene )
	{
		if ( EditorFileDialog(EditorFileDialog_SaveFile, AssetDir, "txt", &editor.showSaveScene, &saveSceneFilepath) )
		{
			saveScene = true;
		}
	}
	if ( saveScene )
	{
		const char *buttons[] = { "Yes", "No", nullptr };
		i32 result = 0;
		if ( ExistsFile(saveSceneFilepath.str) )
		{
			if ( UI_MessageBox(ui, "Save scene", "File already exists. Overwrite contents?", buttons, &result) )
			{
				if ( result == 0 && SceneSaveTxt(engine, saveSceneFilepath.str) ) {
					engine.game.sceneTxtPath = saveSceneFilepath;
					if ( editor.buildAfterSave ) {
						EditorBuildPackage();
					}
				}
				editor.buildAfterSave = false;
				saveScene = false;
			}
		}
		else
		{
			if ( SceneSaveTxt(engine, saveSceneFilepath.str) ) {
				engine.game.sceneTxtPath = saveSceneFilepath;
				if ( editor.buildAfterSave ) {
					EditorBuildPackage();
				}
			}

			editor.buildAfterSave = false;
			saveScene = false;
		}
	}

	if ( editor.showLoadPackage )
	{
		static FilePath filePath = {};
		if ( EditorFileDialog(EditorFileDialog_LoadFile, DataDir, "dat", &editor.showLoadPackage, &filePath) )
		{
			EditorUnselectAll();
			EditorStop();
			SceneRequestLoadPackage(engine, filePath.str);
		}
	}


	if ( editor.showOutliner )
	{
		EditorUpdateUI_Outliner();
	}

	if ( editor.showAssets )
	{
		EditorUpdateUI_Assets();
	}

	if ( editor.showInspector )
	{
		EditorUpdateUI_Inspector();
	}

	if ( editor.showSpriteSheet )
	{
		EditorUpdateUI_SpriteSheet();
	}

	#if USE_PROFILE
	if ( editor.showProfiler )
	{
		EditorUpdateUI_Profiler();
	}
	#endif // USE_PROFILE

	if ( editor.showAbout )
	{
		EditorUpdateUI_About();
	}

	if ( editor.showContextMenu )
	{
		EditorUpdateUI_ContextMenu();
	}

	if ( editor.showSettings )
	{
		EditorUpdateUI_Settings();
	}

	if ( editor.showQuit )
	{
		i32 result = 0;
		const char *buttons[] = { "Yes", "No", nullptr };
		if ( UI_MessageBox(ui, "Quit", "Do you really want to quit?", buttons, &result) )
		{
			if ( result == 0 ) {
				PlatformQuit();
			}
			editor.showQuit = false;
		}
	}

	EditorUpdateUI_DragAndDropLost();
}

#if PLATFORM_ANDROID
static bool GetOrientationTouchId(const Window &window, u32 *touchId)
{
	ASSERT( touchId != 0 );
	for (u32 i = 0; i < ARRAY_COUNT(window.touches); ++i)
	{
		if (window.touches[i].state == TOUCH_STATE_PRESSED &&
			window.touches[i].x0 > window.width/2 )
		{
			*touchId = i;
			return true;
		}
	}
	return false;
}

static bool GetMovementTouchId(const Window &window, u32 *touchId)
{
	ASSERT( touchId != 0 );
	for (u32 i = 0; i < ARRAY_COUNT(window.touches); ++i)
	{
		if (window.touches[i].state == TOUCH_STATE_PRESSED &&
			window.touches[i].x0 <= window.width/2 )
		{
			*touchId = i;
			return true;
		}
	}
	return false;
}
#endif

enum EditorAction
{
	EditorAction_Play,
	EditorAction_Stop,
	EditorAction_Unselect,
	EditorAction_ToggleUI,
	EditorAction_ToggleIcons,
	EditorAction_ToggleColliders,
	EditorAction_ToggleGrid,
	EditorAction_SetMode2D,
	EditorAction_SetMode3D,
	EditorAction_FocusSelection,
	EditorAction_RemoveSelection,
	EditorAction_DuplicateSelection,
	EditorAction_StartMoveDrag,
	EditorAction_StartScaleDrag,
	EditorAction_OpenContextMenu,
	EditorAction_SaveScene,
	EditorAction_LoadScene,
	EditorAction_MoveForward,
	EditorAction_MoveBack,
	EditorAction_MoveLeft,
	EditorAction_MoveRight,
	EditorAction_Count,
};

enum EditorModifier
{
	EditorModifier_None  = 0,
	EditorModifier_Shift = 1 << 0,
	EditorModifier_Ctrl  = 1 << 1,
	EditorModifier_Alt   = 1 << 2,
};

#define EDITOR_STATE_BIT(state) (1u << (state))

constexpr u32 EditorStates_Playing = EDITOR_STATE_BIT(EditorState_Playing);
constexpr u32 EditorStates_Edit2D = EDITOR_STATE_BIT(EditorState_EditEntities) | EDITOR_STATE_BIT(EditorState_EditTiles);
constexpr u32 EditorStates_Edit = EditorStates_Edit2D | EDITOR_STATE_BIT(EditorState_Edit3D);
constexpr u32 EditorStates_Any = EditorStates_Playing | EditorStates_Edit;

struct EditorBinding
{
	Key key;
	u32 modifiers;
	u32 states;
	EditorAction action;
};

static const EditorBinding kEditorBindings[] = {
	{ K_F5,     EditorModifier_None,  EditorStates_Edit,    EditorAction_Play },
	{ K_F5,     EditorModifier_Shift, EditorStates_Playing, EditorAction_Stop },
	{ K_ESCAPE, EditorModifier_None,  EditorStates_Edit,    EditorAction_Unselect },
	{ K_TAB,    EditorModifier_None,  EditorStates_Any,     EditorAction_ToggleUI },
	{ K_I,      EditorModifier_None,  EditorStates_Edit,    EditorAction_ToggleIcons },
	{ K_C,      EditorModifier_None,  EditorStates_Edit,    EditorAction_ToggleColliders },
	{ K_G,      EditorModifier_None,  EditorStates_Edit,    EditorAction_ToggleGrid },
	{ K_2,      EditorModifier_None,  EditorStates_Edit,    EditorAction_SetMode2D },
	{ K_3,      EditorModifier_None,  EditorStates_Edit,    EditorAction_SetMode3D },
	{ K_F,      EditorModifier_None,  EditorStates_Edit,    EditorAction_FocusSelection },
	{ K_DELETE, EditorModifier_None,  EditorStates_Edit,    EditorAction_RemoveSelection },
	{ K_D,      EditorModifier_Shift, EditorStates_Edit,    EditorAction_DuplicateSelection },
	{ K_T,      EditorModifier_None,  EditorStates_Edit2D,  EditorAction_StartMoveDrag },
	{ K_E,      EditorModifier_None,  EditorStates_Edit2D,  EditorAction_StartScaleDrag },
	{ K_S,      EditorModifier_Ctrl,  EditorStates_Edit,    EditorAction_SaveScene },
	{ K_O,      EditorModifier_Ctrl,  EditorStates_Edit,    EditorAction_LoadScene },
	{ K_W,      EditorModifier_None,  EditorStates_Edit,    EditorAction_MoveForward },
	{ K_S,      EditorModifier_None,  EditorStates_Edit,    EditorAction_MoveBack },
	{ K_A,      EditorModifier_None,  EditorStates_Edit,    EditorAction_MoveLeft },
	{ K_D,      EditorModifier_None,  EditorStates_Edit,    EditorAction_MoveRight },
};

static void EditorCheckBindings()
{
	for (u32 i = 0; i < ARRAY_COUNT(kEditorBindings); ++i)
	{
		for (u32 j = i + 1; j < ARRAY_COUNT(kEditorBindings); ++j)
		{
			const EditorBinding &a = kEditorBindings[i];
			const EditorBinding &b = kEditorBindings[j];
			ASSERT( a.key != b.key || a.modifiers != b.modifiers || ( a.states & b.states ) == 0 );
		}
	}
}

struct EditorActions
{
	bool triggered[EditorAction_Count];
	bool active[EditorAction_Count];
	bool snap;
	bool select;
	f32 zoom;
	float2 move;
};

static void EditorBeginInteraction(EditorInteraction interaction, EditorState state)
{
	Editor &editor = GetEditor();
	editor.interaction = interaction;
	editor.interactionState = state;
	editor.interactionStartMouse = GetWindow().mouse.pos;
	editor.interactionStartCamera = editor.camera[editor.cameraType].position;
}

static EditorActions EditorProcessInput()
{
	const Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	const Window &window = GetWindow();
	const Keyboard &keyboard = window.keyboard;
	const Mouse &mouse = window.mouse;
	const Gamepad &gamepad = *GetHost().gamepad;

	EditorActions actions = {};

	const EditorState state = EditorGetState();
	const bool keyboardFree = !engine.ui.wantsKeyboard;
	const bool mouseFree = !engine.ui.wantsMouse;

	if ( editor.interaction != EditorInteraction_None )
	{
		const MouseButton button = editor.interaction == EditorInteraction_Panning ? MOUSE_BUTTON_MIDDLE : MOUSE_BUTTON_LEFT;
		if ( !MouseButtonPressed(mouse, button) || state != editor.interactionState )
		{
			// Select on release if the mouse barely moved: in 3D a click starts as a rotation
			const bool clickInteraction = editor.interaction == EditorInteraction_Selecting || editor.interaction == EditorInteraction_Rotating;
			if ( clickInteraction && state == editor.interactionState )
			{
				const float2 drag = Float2(mouse.pos - editor.interactionStartMouse);
				actions.select = Length(drag) < engine.ui.style.dragClickThreshold;
			}
			editor.interaction = EditorInteraction_None;
		}
	}

	const bool idle = editor.interaction == EditorInteraction_None;

	if ( keyboardFree )
	{
		const u32 modifiers =
			( KeyPressed(keyboard, K_SHIFT) ? EditorModifier_Shift : 0 ) |
			( KeyPressed(keyboard, K_CONTROL) ? EditorModifier_Ctrl : 0 ) |
			( KeyPressed(keyboard, K_ALT) ? EditorModifier_Alt : 0 );

		for (u32 i = 0; i < ARRAY_COUNT(kEditorBindings); ++i)
		{
			const EditorBinding &binding = kEditorBindings[i];
			if ( binding.modifiers == modifiers && ( binding.states & EDITOR_STATE_BIT(state) ) )
			{
				actions.triggered[binding.action] |= KeyPress(keyboard, binding.key);
				actions.active[binding.action] |= KeyPressed(keyboard, binding.key);
			}
		}
	}

	if ( state == EditorState_Playing )
	{
		return actions;
	}

	actions.snap = KeyPressed(keyboard, K_CONTROL);

	// Keyboard
	actions.move.y += actions.active[EditorAction_MoveForward] ? 1.0f : 0.0f;
	actions.move.y -= actions.active[EditorAction_MoveBack] ? 1.0f : 0.0f;
	actions.move.x -= actions.active[EditorAction_MoveLeft] ? 1.0f : 0.0f;
	actions.move.x += actions.active[EditorAction_MoveRight] ? 1.0f : 0.0f;

	// Gamepad
	actions.move += gamepad.leftAxis;

	switch ( state )
	{
		case EditorState_EditEntities:
		case EditorState_EditTiles:
		{
			if ( idle && mouseFree && !editor.gizmo.wantsMouse )
			{
				actions.zoom = mouse.wheel.y;
				actions.triggered[EditorAction_OpenContextMenu] = MouseButtonPress(mouse, MOUSE_BUTTON_RIGHT);

				if ( MouseButtonPress(mouse, MOUSE_BUTTON_MIDDLE) )
				{
					EditorBeginInteraction(EditorInteraction_Panning, state);
				}
				else if ( MouseButtonPress(mouse, MOUSE_BUTTON_LEFT) )
				{
					// While the Tilesets panel is open, left click paints/erases tiles instead of selecting entities
					if ( state == EditorState_EditTiles ) {
						EditorBeginInteraction(EditorInteraction_Painting, state);
					} else {
						EditorBeginInteraction(EditorInteraction_Selecting, state);
					}
				}
			}
			break;
		}
		case EditorState_Edit3D:
		{
			if ( idle && mouseFree )
			{
				actions.zoom = mouse.wheel.y;
				actions.triggered[EditorAction_OpenContextMenu] = MouseButtonPress(mouse, MOUSE_BUTTON_RIGHT);

				if ( MouseButtonPress(mouse, MOUSE_BUTTON_MIDDLE) )
				{
					EditorBeginInteraction(EditorInteraction_Panning, state);
				}
				else if ( MouseButtonPress(mouse, MOUSE_BUTTON_LEFT) )
				{
					const EditorInteraction interaction = KeyPressed(keyboard, K_ALT)
						? EditorInteraction_Orbiting : EditorInteraction_Rotating;
					EditorBeginInteraction(interaction, state);
				}
			}
			break;
		}
		default: INVALID_CODE_PATH();
	}

	return actions;
}

static void EditorUpdateCamera3D(const EditorActions &actions, const Window &window, Camera &camera, f32 deltaSeconds)
{
	const Mouse &mouse = window.mouse;

	float3 dir = { 0, 0, 0 };

	// Camera rotation
	f32 deltaYaw = 0.0f;
	f32 deltaPitch = 0.0f;
#if PLATFORM_ANDROID
	u32 touchId;
	if ( GetOrientationTouchId(window, &touchId) )
	{
		deltaYaw = - window.touches[touchId].dx * ToRadians * 0.2f;
		deltaPitch = - window.touches[touchId].dy * ToRadians * 0.2f;
	}
#else
	const EditorInteraction interaction = GetEditor().interaction;
	if (interaction == EditorInteraction_Rotating || interaction == EditorInteraction_Orbiting) {
		deltaYaw = - mouse.delta.x * ToRadians * 0.2f;
		deltaPitch = - mouse.delta.y * ToRadians * 0.2f;
	}
#endif
	float2 angles = camera.orientation;
	angles.x = angles.x + deltaYaw;
	angles.y = Clamp(angles.y + deltaPitch, -Pi * 0.49, Pi * 0.49);

#if !PLATFORM_ANDROID
	if (interaction == EditorInteraction_Orbiting) {
		const f32 distance = GetEditor().cameraOrbitDistance;
		const float3 pivot = camera.position + distance * ForwardDirectionFromAngles(camera.orientation);
		camera.position = pivot + (-distance) * ForwardDirectionFromAngles(angles);
	}

	if (interaction == EditorInteraction_Panning) {
		const f32 halfHeight = GetEditor().cameraOrbitDistance * Tan(0.5f * camera.fovy * ToRadians);
		const f32 worldPerPixel = 2.0f * halfHeight / window.height;
		const float3 right = RightDirectionFromAngles(angles);
		const float3 up = UpDirectionFromAngles(angles);
		camera.position = camera.position + (-mouse.delta.x * worldPerPixel) * right + (mouse.delta.y * worldPerPixel) * up;
	}
#endif

	camera.orientation = angles;

	if (actions.zoom != 0.0f) {
		Editor &editor = GetEditor();
		const f32 distance = Max(0.1f, editor.cameraOrbitDistance * Pow(1.1f, actions.zoom));
		camera.position = camera.position + (editor.cameraOrbitDistance - distance) * ForwardDirectionFromAngles(angles);
		editor.cameraOrbitDistance = distance;
	}

	// Movement direction
#if PLATFORM_ANDROID
	if ( GetMovementTouchId(window, &touchId) )
	{
		const float3 forward = ForwardDirectionFromAngles(angles);
		const float3 right = RightDirectionFromAngles(angles);
		const f32 scaleForward = -window.touches[touchId].dy;
		const f32 scaleRight = window.touches[touchId].dx;
		dir = Add(Mul(forward, scaleForward), Mul(right, scaleRight));
	}
#else
	dir = Add(Mul(ForwardDirectionFromAngles(angles), actions.move.y), Mul(RightDirectionFromAngles(angles), actions.move.x));
#endif
	dir = NormalizeIfNotZero(dir);

	// Accelerated translation
	static constexpr f32 MAX_SPEED = 100.0f;
	static constexpr f32 ACCELERATION = 50.0f;
	static float3 speed = { 0, 0, 0 };
	const float3 speed0 = speed;

	// Apply acceleration, then limit speed
	speed = Add(speed, Mul(dir, ACCELERATION * deltaSeconds));
	speed = Length(speed) > MAX_SPEED ?  Mul( Normalize(speed), MAX_SPEED) : speed;

	// Based on speed, translate camera position
	const float3 translation = Add( Mul(speed0, deltaSeconds), Mul(speed, 0.5f * deltaSeconds) );
	camera.position = Add(camera.position, translation);

	// Apply deceleration
	speed = Mul(speed, 0.9);
}

static void EditorUpdateInteraction2D(const EditorActions &actions, const Window &window, Camera &camera, f32 deltaSeconds)
{
	Editor &editor = GetEditor();
	const Mouse &mouse = window.mouse;

	const ID selectedEntity = EditorGetSelectedEntity(editor);
	Room *selectedRoom = EditorGetSelectedRoom();

	Gizmo &gizmo = editor.gizmo;
	Gizmo_SetViewportSize(gizmo, uint2{window.width, window.height});
	Gizmo_SetCamera(gizmo, camera.position.xy, 2.0f * camera.height / window.height);
	Gizmo_BeginFrame(gizmo);
	if ( selectedEntity )
	{
		Entity &entity = GetEntity(selectedEntity);
		const f32 snap = actions.snap ? 1.0f : 1.0f / ART_PIXELS_PER_METER;
		const f32 scaleSnap = actions.snap ? 0.5f : 0.0f;
		Gizmo_Transform(gizmo, entity.position, entity.scale, snap, scaleSnap);
	}
	else if ( selectedRoom )
	{
		// The gizmo works from the drag start, so rounding to whole cells each frame loses nothing
		Room &room = *selectedRoom;
		float3 position = Float3(Float2(room.pos), 0.0f);
		Gizmo_Translate(gizmo, position, 1.0f);
		const int2 target = { (i32)Round(position.x), (i32)Round(position.y) };
		if ( target.x != room.pos.x || target.y != room.pos.y )
		{
			MoveRoom(room, target - room.pos);
		}
	}
	Gizmo_EndFrame(gizmo);

	// Camera navigation
	if (editor.interaction == EditorInteraction_Panning)
	{
		const f32 windowHeight = window.height;
		const int2 dragPixels = mouse.pos - editor.interactionStartMouse;
		const float2 dragNorm = {dragPixels.x/windowHeight, dragPixels.y/windowHeight};
		const float2 dragScaled = 2.0f * camera.height * dragNorm;
		camera.position.x = editor.interactionStartCamera.x - dragScaled.x;
		camera.position.y = editor.interactionStartCamera.y + dragScaled.y;
	}

	if (actions.zoom != 0.0f)
	{
		const f32 ar = (f32) window.width / window.height;
		const f32 heightPrev = camera.height;
		camera.height = Max(2.0f, camera.height + actions.zoom);
		const f32 heightDiff = heightPrev - camera.height;
		const f32 widthDiff = ar * heightDiff;
		const f32 xScale = 2.0f * ( (f32) mouse.pos.x / window.width ) - 1.0f;
		const f32 yScale = 1.0 - 2.0f * ( (f32) mouse.pos.y / window.height );
		camera.position.x += widthDiff * xScale;
		camera.position.y += heightDiff * yScale;
	}

	// Interaction with keyboard / gamepad
	const float3 upVector = {0, 1, 0};
	const float3 rightVector = {1, 0, 0};
	const float3 dir = NormalizeIfNotZero(actions.move.x * rightVector + actions.move.y * upVector);

	// Accelerated translation
	static constexpr f32 MAX_SPEED = 25.0f;
	static constexpr f32 ACCELERATION = 50.0f;
	static float3 speed = { 0, 0, 0 };
	const float3 speed0 = speed;

	// Apply acceleration, then limit speed
	speed = Add(speed, Mul(dir, ACCELERATION * deltaSeconds));
	speed = Length(speed) > MAX_SPEED ?  Mul( Normalize(speed), MAX_SPEED) : speed;

	// Based on speed, translate camera position
	const float3 translation = Add( Mul(speed0, deltaSeconds), Mul(speed, 0.5f * deltaSeconds) );
	camera.position = Add(camera.position, translation);

	// Apply deceleration
	if ( Length2(dir) == 0.0f )
	{
		speed = Mul(speed, 0.9);
	}
}

static void EditorBeginSceneEditing(const EditorActions &actions)
{
	const Mouse &mouse = GetWindow().mouse;
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	Scene &scene = engine.scene;
	const Camera &camera = editor.camera[ProjectionOrthographic];

	if (actions.select)
	{
		const EditorViewportIcon iconHit = editor.showIcons
			? EditorPickIcon(mouse.pos)
			: EditorViewportIcon{ .type = EditorSelectedType_None };
		if ( iconHit.type == EditorSelectedType_Room ) {
			EditorSelectRoom(iconHit.id);
		} else if ( iconHit.type == EditorSelectedType_Entity ) {
			EditorSelectEntity(iconHit.id);
		} else {
			editor.selectEntity = true;
		}
	}
	else if ( editor.selectEntity )
	{
		editor.selectEntity = false;

		WaitDeviceIdle(gpu);
		// What the id pass wrote is a draw id, not an ID: its low half is the entity's
		// ID slot, the high half its position in the array at the time it was drawn
		const u32 drawId = *(u32*)GetBufferPtr(gpu, engine.gfx.selectionBuffer);
		const ID entityId = EntityFromDrawId(drawId);

		if (entityId)
		{
			EditorSelectEntity(entityId);
		}
		else
		{
			EditorUnselectAll();
		}
	}

	if (editor.interaction == EditorInteraction_Painting)
	{
		Layer *contextLayer = EditorGetContextLayer();
		if (contextLayer)
		{
			const int2 gridCoord = GetGridTileCoord(engine, camera, mouse.pos);

			Layer &layer = *contextLayer;

			if ( layer.isCollider )
			{
				const u32 collider =
					editor.context.tool == EditorTool_ColliderSolid ? COLLIDER_SOLID
					: editor.context.tool == EditorTool_ColliderPlatform ? COLLIDER_PLATFORM
					: editor.context.tool == EditorTool_ColliderLadder ? COLLIDER_LADDER
					: 0;
				SetGridTileAtCoord(engine, layer, collider, gridCoord);
			}
			else
			{
				const ID spriteId = editor.context.tool == EditorTool_Draw
					? editor.context.spriteId : ID{};
				SetGridTileAtCoord(engine, layer, spriteId, gridCoord);
			}
		}
	}
}

static void EditorDrawColliderCells(const Room &room, const Layer &layer)
{
	const float4 colliderColors[] = {
		{0.0, 0.0, 0.0, 0.0},
		{1.0, 0.0, 0.0, 0.3},
		{1.0, 0.5, 0.0, 0.3},
		{0.0, 0.6, 1.0, 0.3},
	};

	for (u32 i = 0; i < ARRAY_COUNT(layer.cells.chunks); ++i)
	{
		for (const CellChunk *chunk = layer.cells.chunks[i]; chunk; chunk = chunk->next)
		{
			for (i32 y = 0; y < CELL_CHUNK_SIZE; ++y)
			{
				for (i32 x = 0; x < CELL_CHUNK_SIZE; )
				{
					const u32 collider = chunk->cells[x][y].collider;
					const i32 runStart = x;
					while ( x < CELL_CHUNK_SIZE && chunk->cells[x][y].collider == collider ) { ++x; }
					if ( collider != 0 )
					{
						const float2 runWorldPos = Float2(room.origin + int2{chunk->x + runStart, chunk->y + y});
						DrawBox(runWorldPos, float2{(f32)(x - runStart), 1}, colliderColors[collider]);
					}
				}
			}
		}
	}
}

void EditorDebugDraw()
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();

	Room *contextRoom = EditorGetContextRoom();
	Layer *contextLayer = EditorGetContextLayer();

	if (contextLayer != nullptr)
	{
		Layer &layer = *contextLayer;
		const float2 pos = Float2(layer.pos);
		const float2 size = LayerSize(layer);
		DrawBoxOutline(pos, size, ColorOrange);

		if (EditorMode2D())
		{
			const Mouse &mouse = GetWindow().mouse;
			const float2 worldPos = Floor(GetWorld2DCoord(engine, editor.camera[ProjectionOrthographic], mouse.pos));

			if ( layer.isCollider )
			{
				const float4 color = {1.0, 0.0, 0.0, 0.3};

				if ( !UI_IsHovered(engine.ui) )
				{
					DrawBox(worldPos, float2{1, 1}, color);
				}

				if ( !editor.showColliders )
				{
					EditorDrawColliderCells(*contextRoom, layer);
				}
			}
			else
			{
				const ID spriteId = editor.context.spriteId;
				if ( spriteId )
				{
					const float4 color = {1, 1, 1, 0.3};
					DrawSprite(spriteId, worldPos, color);
				}
			}
		}
	}
	else if (contextRoom != nullptr)
	{
		const Room &room = *contextRoom;
		const float4 outerBounds = RoomOuterBounds(room);
		const float4 innerBounds = RoomInnerBounds(room);
		DrawBoxOutline(outerBounds.xy, outerBounds.zw - outerBounds.xy, ColorRed);
		DrawBoxOutline(innerBounds.xy, innerBounds.zw - innerBounds.xy, ColorOrange);
	}

	if (editor.showColliders)
	{
		const Scene &scene = engine.scene;

		for (u32 i = 0; i < scene.roomCount; ++i)
		{
			const Room &room = scene.rooms[i];
			for (u32 j = 0; j < ARRAY_COUNT(room.layers); ++j)
			{
				const Layer &layer = room.layers[j];
				if ( layer.initialized && layer.isCollider )
				{
					EditorDrawColliderCells(room, layer);
				}
			}
		}

		const EditorSelection &selected = editor.inspector.selected;
		const u32 colliderCount = scene.componentPools[ComponentType_Collider].count;
		for (u32 i = 0; i < colliderCount; ++i)
		{
			const ColliderComponent &collider = scene.colliderComponents[i];
			const Entity &entity = GetEntity(collider.entityId);
			const bool isSelected = selected.type == EditorSelectedType_Entity && selected.id == collider.entityId;
			DrawBoxOutline(entity.position.xy + collider.offset, collider.size, isSelected ? ColorOrange : ColorGreen);
		}
	}

	const EditorSelection &selected = editor.inspector.selected;

	if (selected.type == EditorSelectedType_Entity)
	{
		if (HasComponents(engine.scene, selected.id, Component_Trigger))
		{
			const Entity &entity = GetEntity(selected.id);
			const TriggerComponent &trigger = GetTrigger(engine, selected.id);
			DrawBoxOutline(entity.position.xy, trigger.size, ColorOrange);
		}

		if (HasComponents(engine.scene, selected.id, Component_CameraRegion))
		{
			const Entity &entity = GetEntity(selected.id);
			const CameraRegionComponent &region = *(const CameraRegionComponent*)GetComponentSlot(engine.scene, selected.id, ComponentType_CameraRegion);
			DrawBoxOutline(entity.position.xy + region.offset, region.size, ColorOrange);
		}
	}

	if (editor.showIcons)
	{
		const Camera &camera = editor.camera[editor.cameraType];
		const float3 right = RightDirectionFromAngles(camera.orientation);
		const float3 up = UpDirectionFromAngles(camera.orientation);
		const f32 windowHeight = (f32)GetWindow().height;

		Scratch scratch;
		EditorViewportIcon *icons;
		const u32 iconCount = EditorGatherIcons(scratch.arena, icons);
		for (u32 i = 0; i < iconCount; ++i)
		{
			const EditorViewportIcon &icon = icons[i];
			const f32 halfHeight = EditorViewHalfHeight(camera, icon.pos);
			if ( halfHeight <= 0.0f ) { continue; }

			const f32 size = kIconSizePixels * 2.0f * halfHeight / windowHeight;
			const float3 origin = icon.pos + (-icon.pivot.x * size) * right + (-icon.pivot.y * size) * up;
			const bool isSelected = icon.type == EditorSelectedType_Room
				? selected.type == EditorSelectedType_Room && editor.context.roomId == icon.id
				: selected.type == EditorSelectedType_Entity && selected.id == icon.id;
			DrawImage(icon.image, origin, size * right, size * up, isSelected ? ColorOrange : ColorWhite);
		}
	}
}

static FileNode *GetFreeFileNode()
{
	Editor &editor = GetEditor();
	ASSERT(editor.freeNodes != nullptr);
	FileNode *res = editor.freeNodes;
	editor.freeNodes = res->next;
	if ( editor.freeNodes) { editor.freeNodes->prev = nullptr; }
	res->type = FileNodeType_COUNT,
	res->filename = nullptr;
	res->next = nullptr;
	res->prev = nullptr;
	res->child = nullptr;
	return res;
}

static void FreeFileNode(FileNode *node)
{
	Editor &editor = GetEditor();
	FileNode *first = editor.freeNodes;
	if (first) { first->prev = node; }
	node->prev = nullptr;
	node->next = first;
	editor.freeNodes = node;
}

static FileNode * InsertFileNode(FileNode *node, FileNode *first)
{
	if ( first ) {
		first->prev = node;
	}
	node->next = first;
	node->prev = nullptr;
	return node;
}

static FilePath EditorConfigPath()
{
	return MakePath(ProjectDir, "ilu.cfg");
}

static void EditorLoadConfig()
{
	Engine &engine = GetEngine();
	Settings &settings = engine.settings;
	EditorConfig &config = GetEditor().config;

	Scratch scratch;
	const FilePath path = EditorConfigPath();
	const DataChunk *file = ExistsFile(path.str) ? PushFile(scratch.arena, path.str) : nullptr;
	if ( file )
	{
		StrReplace((char*)file->bytes, '\r', ' ');

		String lines[32];
		u32 lineCount = 0;
		StrSplit(MakeString(file->chars), '\n', lines, lineCount, ARRAY_COUNT(lines));

		for (u32 i = 0; i < lineCount; ++i)
		{
			String tokens[2];
			u32 tokenCount = 0;
			StrSplit(lines[i], '=', tokens, tokenCount, ARRAY_COUNT(tokens));
			if ( tokenCount < 2 ) {
				continue;
			}

			const String &key = tokens[0];
			const String &value = tokens[1];

			if ( StrEq(key, "last_scene") && value.size < MAX_PATH_LENGTH ) {
				StrCopy(config.lastScene.str, value);
			} else if ( StrEq(key, "hot_reload") ) {
				settings.hotReload = StrToBool(value);
			} else if ( StrEq(key, "emulate_touches") ) {
				settings.emulateTouches = StrToBool(value);
			} else {
				LOG(Warning, "ilu.cfg: ignored setting <%.*s>\n", (i32)key.size, key.str);
			}
		}
	}

	config.settings = settings;

	if ( ExistsFile(config.lastScene.str) ) {
		SceneRequestLoadTxt(engine, config.lastScene.str);
	}
}

static void EditorSaveConfigIfChanged()
{
	const Engine &engine = GetEngine();
	const Settings &settings = engine.settings;
	EditorConfig &config = GetEditor().config;

	// The path is only set once a scene was loaded or saved, so one that fails is never remembered
	const FilePath &scenePath = engine.game.sceneTxtPath;

	if ( !StrEq(scenePath.str, config.lastScene.str) ||
		config.settings.hotReload != settings.hotReload ||
		config.settings.emulateTouches != settings.emulateTouches )
	{
		config.lastScene = scenePath;
		config.settings = settings;

		char text[MAX_PATH_LENGTH + 128];
		const i32 size = SPrintf(text,
			"last_scene = %s\n"
			"hot_reload = %d\n"
			"emulate_touches = %d\n",
			config.lastScene.str, settings.hotReload, settings.emulateTouches);

		WriteEntireFile(EditorConfigPath().str, text, size);
	}
}

static void EditorUpdateWindowTitle()
{
	Editor &editor = GetEditor();
	const FilePath &scenePath = GetEngine().game.sceneTxtPath;

	if ( !StrEq(scenePath.str, editor.titleScene.str) )
	{
		editor.titleScene = scenePath;

		const char *separator = StrCharR(scenePath.str, '/');
		const char *filename = separator ? separator + 1 : scenePath.str;

		char title[MAX_PATH_LENGTH];
		SPrintf(title, *filename ? "ilu - %s" : "ilu", filename);
		SetWindowTitle(title);
	}
}

void EditorInitialize(Engine &engine)
{
	Editor &editor = GetEditor();

	Gizmo_Initialize(editor.gizmo, engine.ui);
	EditorCheckBindings();

	editor.showUI = true;
	editor.showOutliner = true;
	editor.showAssets = true;
	editor.showInspector = true;
	editor.showSpriteSheet = false;
	editor.showProfiler = false;
	editor.showGrid = true;
	editor.showIcons = true;

	editor.showAbout = false;
	editor.showSettings = false;
	editor.showQuit = false;

	// Zero is a valid layer index, so "nothing selected" has to be set explicitly
	editor.context.roomId = {};
	editor.context.layerIndex = EditorNoLayer;

	// projectionType is derived from the array index so it can never drift out of sync with it
	for (u32 i = 0; i < ProjectionTypeCount; ++i)
	{
		editor.camera[i].projectionType = (ProjectionType)i;
	}

	editor.camera[ProjectionPerspective].position = {0, 1, 2};
	editor.camera[ProjectionPerspective].orientation = {0, -0.45f};
	editor.camera[ProjectionPerspective].fovy = 60.0f;
	editor.camera[ProjectionPerspective].znear = 0.1f;
	editor.camera[ProjectionPerspective].zfar = 1000.0f;
	editor.cameraOrbitDistance = Length(editor.camera[ProjectionPerspective].position);

	editor.camera[ProjectionOrthographic].position = {0, 0, -5};
	editor.camera[ProjectionOrthographic].orientation = {};
	editor.camera[ProjectionOrthographic].height = 8.0;
	editor.camera[ProjectionOrthographic].znear = -20.0f;
	editor.camera[ProjectionOrthographic].zfar = 100.0f;

	editor.cameraType = ProjectionOrthographic;
	SetCamera(editor.camera[ProjectionOrthographic]);

	editor.spriteSheet.textureId = {};
	editor.inspector.voiceHandle = INVALID_VOICE_HANDLE;

	editor.iconAsset = EditorLoadIcon("editor/file_32x32.png", "file_32x32");
	editor.iconWav = EditorLoadIcon("editor/wav_32x32.png", "wav_32x32");
	editor.iconMod = EditorLoadIcon("editor/mod_32x32.png", "mod_32x32");
	editor.iconImg = EditorLoadIcon("editor/img_32x32.png", "img_32x32");
	editor.iluLogo = EditorLoadIcon("editor/ilu_logo.png", "ilu_logo");

	editor.gizmoIcons[ComponentType_Light] = EditorLoadIcon("editor/light_32.png", "icon_light");
	editor.gizmoIcons[ComponentType_Particles] = EditorLoadIcon("editor/fx_32.png", "icon_fx");
	editor.gizmoIcons[ComponentType_Script] = EditorLoadIcon("editor/script_32.png", "icon_script");
	editor.gizmoIcons[ComponentType_CameraRegion] = EditorLoadIcon("editor/camera_region_32.png", "icon_camera_region");
	editor.gizmoIcons[ComponentType_Trigger] = EditorLoadIcon("editor/trigger_32.png", "icon_trigger");
	editor.gizmoIcons[ComponentType_Count] = EditorLoadIcon("editor/entity_32.png", "icon_entity");
	editor.roomIcon = EditorLoadIcon("editor/room_32.png", "icon_room");

	EditorUnselectAll();

	// Make a liked list of free file nodes
	constexpr u32 maxFileNodes = 4096;
	editor.freeNodes = PushZeroArray(GlobalArena, FileNode, maxFileNodes);
	for (u32 i = 0; i < maxFileNodes; ++i) {
		if ( i < maxFileNodes - 1) {
			editor.freeNodes[i].next = &editor.freeNodes[i+1];
		}
		if ( i > 0 ) {
			editor.freeNodes[i].prev = &editor.freeNodes[i-1];
		}
	}
	editor.root = nullptr;

	// Read the asset directory contents into file nodes
	Dir dir;
	if ( OpenDir(dir, AssetDir) )
	{
		DirEntry entry;
		while ( ReadDir(dir, entry) )
		{
			FileNode *node = GetFreeFileNode();
			node->filename = InternString(entry.name);
			node->type = IsImgFile(entry.name) ? FileNodeType_Image :
						IsMusicFile(entry.name) ? FileNodeType_Music :
						IsWavFile(entry.name) ? FileNodeType_Sound:
						FileNodeType_COUNT;
			editor.root = InsertFileNode(node, editor.root);
		}

		CloseDir(dir);
	}

	EditorLoadConfig();
}

static void EditorFocusSelection()
{
	Editor &editor = GetEditor();
	const Window &window = GetWindow();
	Camera camera = editor.camera[editor.cameraType];
	const bool isOrtho = camera.projectionType == ProjectionOrthographic;
	const float3 forward = ForwardDirectionFromAngles(camera.orientation);
	const EditorSelectedType selectedType = editor.inspector.selected.type;
	const bool roomSelected = selectedType == EditorSelectedType_Room || selectedType == EditorSelectedType_Layer;

	if ( const Room *room = roomSelected ? EditorGetContextRoom() : nullptr )
	{
		const float4 bounds = RoomOuterBounds(*room);
		const float2 center = 0.5f * (bounds.xy + bounds.zw);
		const float2 halfSize = 0.5f * (bounds.zw - bounds.xy);
		const f32 aspect = (f32)window.width / window.height;
		const f32 halfHeight = Max(2.0f, 1.1f * Max(halfSize.y, halfSize.x / aspect));
		if ( isOrtho ) {
			camera.position.x = center.x;
			camera.position.y = center.y;
			camera.height = halfHeight;
		} else {
			const f32 distance = halfHeight / Tan(0.5f * camera.fovy * ToRadians);
			camera.position = Float3(center, 0.0f) + (-distance) * forward;
			editor.cameraOrbitDistance = distance;
		}
	}
	else if ( const ID entityId = EditorGetSelectedEntity(editor) )
	{
		const float3 target = GetEntity(entityId).position;
		const f32 halfHeight = 6.0f;
		if ( isOrtho ) {
			camera.position.x = target.x;
			camera.position.y = target.y;
			camera.height = halfHeight;
		} else {
			const f32 distance = halfHeight / Tan(0.5f * camera.fovy * ToRadians);
			camera.position = target + (-distance) * forward;
			editor.cameraOrbitDistance = distance;
		}
	}

	editor.cameraFocusing = true;
	editor.cameraFocusType = editor.cameraType;
	editor.cameraFocusPosition = camera.position;
	editor.cameraFocusHeight = camera.height;
}

static void EditorUpdateCameraFocus(const EditorActions &actions, f32 deltaSeconds)
{
	Editor &editor = GetEditor();
	if ( !editor.cameraFocusing ) {
		return;
	}

	const bool userMovedCamera =
		editor.cameraType != editor.cameraFocusType ||
		editor.interaction == EditorInteraction_Panning ||
		editor.interaction == EditorInteraction_Rotating ||
		editor.interaction == EditorInteraction_Orbiting ||
		actions.zoom != 0.0f ||
		actions.move.x != 0.0f || actions.move.y != 0.0f;
	if ( userMovedCamera ) {
		editor.cameraFocusing = false;
		return;
	}

	Camera &camera = editor.camera[editor.cameraFocusType];
	const f32 t = 1.0f - Exp(-12.0f * deltaSeconds);
	camera.position = Lerp(camera.position, editor.cameraFocusPosition, t);
	camera.height = Lerp(camera.height, editor.cameraFocusHeight, t);

	if ( Length(FromTo(camera.position, editor.cameraFocusPosition)) < 0.001f &&
	     Abs(camera.height - editor.cameraFocusHeight) < 0.001f )
	{
		camera.position = editor.cameraFocusPosition;
		camera.height = editor.cameraFocusHeight;
		editor.cameraFocusing = false;
	}
}

static void EditorApplyActions(const EditorActions &actions)
{
	Engine &engine = GetEngine();
	Editor &editor = GetEditor();
	const bool *triggered = actions.triggered;

	if ( triggered[EditorAction_Play] )
	{
		EditorPlay();
	}
	else if ( triggered[EditorAction_Stop] )
	{
		EditorStop();
	}
	else if ( triggered[EditorAction_Unselect] )
	{
		// Escape also cancels a gizmo drag, which must keep the entity selected
		if ( editor.gizmo.active == GizmoHandle_None )
		{
			EditorUnselectAll();
		}
	}
	else if ( triggered[EditorAction_ToggleUI] )
	{
		editor.showUI = !editor.showUI;
	}

	if ( triggered[EditorAction_OpenContextMenu] && EditorMode2D() )
	{
		const Camera &camera = editor.camera[ProjectionOrthographic];
		editor.contextMenuWorldPos = GetWorld2DCoord(engine, camera, GetWindow().mouse.pos);
		editor.showContextMenu = true;
	}

	if (triggered[EditorAction_ToggleIcons])
	{
		editor.showIcons = !editor.showIcons;
	}

	if (triggered[EditorAction_ToggleColliders])
	{
		editor.showColliders = !editor.showColliders;
	}

	if (triggered[EditorAction_ToggleGrid])
	{
		editor.showGrid = !editor.showGrid;
	}

	if (triggered[EditorAction_SetMode2D])
	{
		EditorSetMode2D();
	}

	if (triggered[EditorAction_SetMode3D])
	{
		EditorSetMode3D();
	}

	if (triggered[EditorAction_FocusSelection])
	{
		EditorFocusSelection();
	}

	if (triggered[EditorAction_SaveScene])
	{
		EditorSaveScene();
	}

	if (triggered[EditorAction_LoadScene])
	{
		editor.showUI = true;
		editor.showLoadScene = true;
	}

	// Delete takes any selection, the rest of the shortcuts only act on an entity
	if (triggered[EditorAction_RemoveSelection])
	{
		EditorRemoveSelection();
	}

	if ( EditorGetSelectedRoom() && triggered[EditorAction_StartMoveDrag] )
	{
		Gizmo_StartModalDrag(editor.gizmo, GizmoHandle_MoveXY);
	}

	const ID selectedEntity = EditorGetSelectedEntity(editor);
	if ( !selectedEntity )
	{
		return;
	}

	if (triggered[EditorAction_DuplicateSelection])
	{
		const ID newEntity = DuplicateEntity(engine, selectedEntity);
		EditorSelectEntity(newEntity);
		Gizmo_StartModalDrag(editor.gizmo, GizmoHandle_MoveXY);
	}
	else if (triggered[EditorAction_StartMoveDrag])
	{
		Gizmo_StartModalDrag(editor.gizmo, GizmoHandle_MoveXY);
	}
	else if (triggered[EditorAction_StartScaleDrag])
	{
		Gizmo_StartModalDrag(editor.gizmo, GizmoHandle_Scale);
	}
}

void EditorUpdate(Engine &engine)
{
	Editor &editor = GetEditor();
	const Window &window = GetWindow();
	Graphics &gfx = engine.gfx;

#if USE_PROFILE
	editor.frameMillis[editor.frameMillisIndex] = 1000.0f * engine.time.deltaSeconds;
	editor.frameMillisIndex = (editor.frameMillisIndex + 1) % MAX_PROFILE_FRAMES;
#endif // USE_PROFILE

	EditorSaveConfigIfChanged();
	EditorUpdateWindowTitle();

	const EditorActions actions = EditorProcessInput();
	EditorApplyActions(actions);

	EditorUpdateInspectedAsset();

	if ( editor.showUI )
	{
		EditorUpdateUI();
	}

	// Avoid Editor interaction
	if ( engine.game.runState != GameStateStopped )
	{
		return;
	}

	EditorUpdateCameraFocus(actions, engine.time.deltaSeconds);

	if (EditorMode3D())
	{
		EditorUpdateCamera3D(actions, window, editor.camera[ProjectionPerspective], engine.time.deltaSeconds);

		SetCamera(editor.camera[ProjectionPerspective]);
	}
	else
	{
		EditorUpdateInteraction2D(actions, window, editor.camera[ProjectionOrthographic], engine.time.deltaSeconds);
		SetCamera(editor.camera[ProjectionOrthographic]);
	}

	EditorBeginSceneEditing(actions);

	EditorDebugDraw();
}

void EditorRender(Engine &engine, CommandList &commandList)
{
	Editor &editor = GetEditor();
	Graphics &gfx = engine.gfx;
	Scene &scene = engine.scene;
	const u32 frameSlot = GetFrameSlot(gpu);
	const Buffer vertexBuffer = gfx.globalVertexArena.buffer;
	const Buffer indexBuffer = gfx.globalIndexArena.buffer;

	if ( editor.selectEntity )
	{
		BeginDebugGroup(commandList, "Entity selection", ColorBlack);

		{ // Draw entity IDs
			// Draw id 0 is the background: no live entity ever has ID slot 0
			SetClearColorU32(commandList, 0, 0);

			BeginRenderPass(commandList, gfx.renderTargets.idFramebuffer );

			const uint2 framebufferSize = GetFramebufferSize(gpu, gfx.renderTargets.idFramebuffer);
			SetViewportAndScissor(commandList, framebufferSize);

			SetPipeline(commandList, gfx.pipelines[Pipeline_ModelId]);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);

			SetVertexBuffer(commandList, vertexBuffer);
			SetIndexBuffer(commandList, indexBuffer);

			for (u32 i = 0; i < scene.entityCount; ++i)
			{
				const Entity &entity = scene.entities[i];

				if ( !entity.visible || entity.culled ) continue;
				if ( !EntityMaterialId(scene, entity.id) ) continue;
				const ModelComponent &model = GetModel(scene, entity.id);

				// Draw!!!
				const u32 indexCount = model.indices.size/2; // div 2 (2 bytes per index)
				const u32 firstIndex = model.indices.offset/2; // div 2 (2 bytes per index)
				const i32 firstVertex = model.vertices.offset/sizeof(Vertex); // assuming all vertices in the buffer are the same
				DrawIndexed(commandList, indexCount, firstIndex, firstVertex, EntityDrawId(scene, scene.entities[i].id), 1);
			}

			{ // Sprite entities
				const u32 spriteIndexCount = gfx.spriteIndices.size / sizeof(Index);
				const u32 spriteFirstIndex = gfx.spriteIndices.offset / sizeof(Index);
				const i32 spriteFirstVertex = gfx.spriteVertices.offset / sizeof(Vertex);

				SetPipeline(commandList, gfx.pipelines[Pipeline_SpriteId]);

				for (u32 i = 0; i < scene.entityCount; ++i)
				{
					const Entity &entity = scene.entities[i];

					if ( !entity.visible || entity.culled ) continue;
					if ( !EntitySpriteId(scene, entity.id) ) continue;

					DrawIndexed(commandList, spriteIndexCount, spriteFirstIndex, spriteFirstVertex, EntityDrawId(scene, scene.entities[i].id), 1);
				}
			}

			EndRenderPass(commandList);
		}

		{ // Write entity ID under mouse cursor into selection buffer

			SetPipeline(commandList, gfx.pipelines[Pipeline_ComputeSelect]);

			const BindGroupDesc bindGroupDesc = {
				.layout = GetPipelineBindGroupLayout(gpu, gfx.pipelines[Pipeline_ComputeSelect], 3),
				.bindings = {
					{ .index = 0, .bufferView = gfx.selectionBufferView },
					{ .index = 1, .image = gfx.renderTargets.idImage },
				},
			};
			const BindGroup dynamicBindGroup = CreateFullBindGroup(gpu, bindGroupDesc, gfx.dynamicBindGroupAllocator[frameSlot]);

			SetBindGroup(commandList, 0, dynamicBindGroup);
			SetBindGroup(commandList, 0, gfx.globalBindGroups[frameSlot]);
			SetBindGroup(commandList, 3, dynamicBindGroup);

			TransitionImageLayout(commandList, gfx.renderTargets.idImage, ImageStateRenderTarget, ImageStateShaderInput, 0, 1);

			Dispatch(commandList, 1, 1, 1);

			TransitionImageLayout(commandList, gfx.renderTargets.idImage, ImageStateShaderInput, ImageStateRenderTarget, 0, 1);
		}

		EndDebugGroup(commandList);
	}
}
