
static void InputAccumulate(InputAccumulator &input, const Gamepad &newGamepad, const Keyboard &newKeyboard, const Touch *newTouches)
{
	// Keyboard
	for (u32 i = 0; i < K_COUNT; ++i)
	{
		const KeyState newState = newKeyboard.keys[i];
		KeyState &state = input.keyboard.keys[i];

		if (newState == KEY_STATE_PRESS)
		{
			// Latch the edge until a fixed step consumes it
			state = KEY_STATE_PRESS;
			input.keyPendingRelease[i] = false;
		}
		else if (newState == KEY_STATE_RELEASE)
		{
			if (state == KEY_STATE_PRESS) {
				// The press was not consumed yet: keep it and release right after
				input.keyPendingRelease[i] = true;
			} else {
				state = KEY_STATE_RELEASE;
			}
		}
	}

	// Gamepad
	for (u32 i = 0; i < ARRAY_COUNT(input.gamepad.buttons); ++i)
	{
		const ButtonState newState = newGamepad.buttons[i];
		ButtonState &state = input.gamepad.buttons[i];

		if (newState == BUTTON_STATE_PRESS)
		{
			// Latch the edge until a fixed step consumes it
			state = BUTTON_STATE_PRESS;
			input.buttonPendingRelease[i] = false;
		}
		else if (newState == BUTTON_STATE_RELEASE)
		{
			if (state == BUTTON_STATE_PRESS) {
				// The press was not consumed yet: keep it and release right after
				input.buttonPendingRelease[i] = true;
			} else {
				state = BUTTON_STATE_RELEASE;
			}
		}
	}
	input.gamepad.leftTrigger = newGamepad.leftTrigger;
	input.gamepad.rightTrigger = newGamepad.rightTrigger;
	input.gamepad.leftAxis = newGamepad.leftAxis;
	input.gamepad.rightAxis = newGamepad.rightAxis;

	// Touches
	for (u32 i = 0; i < ARRAY_COUNT(input.touches); ++i)
	{
		const Touch &newTouch = newTouches[i];
		Touch &touch = input.touches[i];

		if (newTouch.state == TOUCH_STATE_PRESS)
		{
			touch.state = TOUCH_STATE_PRESS;
			touch.x0 = newTouch.x0;
			touch.y0 = newTouch.y0;
			input.touchPendingRelease[i] = false;
		}
		else if (newTouch.state == TOUCH_STATE_RELEASE)
		{
			if (touch.state == TOUCH_STATE_PRESS) {
				input.touchPendingRelease[i] = true;
			} else {
				touch.state = TOUCH_STATE_RELEASE;
			}
		}

		touch.x = newTouch.x;
		touch.y = newTouch.y;
		touch.dx += newTouch.dx;
		touch.dy += newTouch.dy;
	}
}

static Touch MouseAsTouch(const Mouse &mouse)
{
	const ButtonState button = mouse.buttons[MOUSE_BUTTON_LEFT];
	const TouchState state =
		button == BUTTON_STATE_PRESS   ? TOUCH_STATE_PRESS :
		button == BUTTON_STATE_PRESSED ? TOUCH_STATE_PRESSED :
		button == BUTTON_STATE_RELEASE ? TOUCH_STATE_RELEASE :
		TOUCH_STATE_IDLE;

	const Touch touch = {
		.x0 = (f32)mouse.pos.x,
		.y0 = (f32)mouse.pos.y,
		.x = (f32)mouse.pos.x,
		.y = (f32)mouse.pos.y,
		.dx = (f32)mouse.delta.x,
		.dy = (f32)mouse.delta.y,
		.state = state,
	};
	return touch;
}

static void InputConsume(InputAccumulator &input)
{
	// Keyboard
	for (u32 i = 0; i < K_COUNT; ++i)
	{
		KeyState &state = input.keyboard.keys[i];

		if (state == KEY_STATE_PRESS)
		{
			state = input.keyPendingRelease[i] ? KEY_STATE_RELEASE : KEY_STATE_PRESSED;
			input.keyPendingRelease[i] = false;
		}
		else if (state == KEY_STATE_RELEASE)
		{
			state = KEY_STATE_IDLE;
		}
	}

	// Gamepad
	for (u32 i = 0; i < ARRAY_COUNT(input.gamepad.buttons); ++i)
	{
		ButtonState &state = input.gamepad.buttons[i];

		if (state == BUTTON_STATE_PRESS)
		{
			state = input.buttonPendingRelease[i] ? BUTTON_STATE_RELEASE : BUTTON_STATE_PRESSED;
			input.buttonPendingRelease[i] = false;
		}
		else if (state == BUTTON_STATE_RELEASE)
		{
			state = BUTTON_STATE_IDLE;
		}
	}

	// Touches
	for (u32 i = 0; i < ARRAY_COUNT(input.touches); ++i)
	{
		Touch &touch = input.touches[i];

		if (touch.state == TOUCH_STATE_PRESS)
		{
			touch.state = input.touchPendingRelease[i] ? TOUCH_STATE_RELEASE : TOUCH_STATE_PRESSED;
			input.touchPendingRelease[i] = false;
		}
		else if (touch.state == TOUCH_STATE_RELEASE)
		{
			touch.state = TOUCH_STATE_IDLE;
		}
		touch.dx = 0.0f;
		touch.dy = 0.0f;
	}
}

static void GameSetInput(GameInput &out, const InputAccumulator &input, const Window &window, const Graphics &gfx, bool touchesEnabled, bool virtualControls)
{
	out = {};
	out.touchesEnabled = touchesEnabled;

	// Keyboard
	const Keyboard &keyboard = input.keyboard;
	out.move.x += KeyPressed(keyboard, K_D) ? 1.0f : 0.0f;
	out.move.x -= KeyPressed(keyboard, K_A) ? 1.0f : 0.0f;
	out.move.y += KeyPressed(keyboard, K_W) ? 1.0f : 0.0f;
	out.move.y -= KeyPressed(keyboard, K_S) ? 1.0f : 0.0f;
	out.jump.press = KeyPress(keyboard, K_SPACE);
	out.jump.pressed = KeyPressed(keyboard, K_SPACE);
	out.jump.release = KeyRelease(keyboard, K_SPACE);
	out.action.press = KeyPress(keyboard, K_RETURN);
	out.action.pressed = KeyPressed(keyboard, K_RETURN);
	out.action.release = KeyRelease(keyboard, K_RETURN);
	out.menu.press = KeyPress(keyboard, K_ESCAPE) || KeyPress(keyboard, K_P);
	out.menu.pressed = KeyPressed(keyboard, K_ESCAPE) || KeyPressed(keyboard, K_P);
	out.menu.release = KeyRelease(keyboard, K_ESCAPE) || KeyRelease(keyboard, K_P);

	// Gamepad
	const Gamepad &gamepad = input.gamepad;
	out.move += gamepad.leftAxis;
	out.jump.press |= ButtonPress(gamepad.a);
	out.jump.pressed |= ButtonPressed(gamepad.a);
	out.jump.release |= ButtonRelease(gamepad.a);
	out.action.press |= ButtonPress(gamepad.x);
	out.action.pressed |= ButtonPressed(gamepad.x);
	out.action.release |= ButtonRelease(gamepad.x);
	out.menu.press |= ButtonPress(gamepad.start);
	out.menu.pressed |= ButtonPressed(gamepad.start);
	out.menu.release |= ButtonRelease(gamepad.start);

	// Touch
	const f32 stickRadius = 0.1f * window.height;
	const f32 stickDeadZone = 0.2f;
	for (u32 i = 0; i < ARRAY_COUNT(input.touches); ++i)
	{
		const Touch &touch = input.touches[i];
		if (touch.state == TOUCH_STATE_IDLE) { continue; }

		const bool down = touch.state == TOUCH_STATE_PRESS || touch.state == TOUCH_STATE_PRESSED;

		GameTouch &gameTouch = out.touches[i];
		gameTouch.pos = WindowToGuiPosition(gfx, window, float2{ touch.x, touch.y });
		gameTouch.startPos = WindowToGuiPosition(gfx, window, float2{ touch.x0, touch.y0 });
		gameTouch.button.press = touch.state == TOUCH_STATE_PRESS;
		gameTouch.button.pressed = down;
		gameTouch.button.release = touch.state == TOUCH_STATE_RELEASE;

		if ( virtualControls )
		{
			if (touch.x0 <= 0.5f * window.width)
			{
				if (down)
				{
					const float2 stick = float2{ touch.x - touch.x0, touch.y0 - touch.y } / stickRadius;
					const f32 length = Length(stick);
					if (length > stickDeadZone) {
						const f32 magnitude = Min((length - stickDeadZone) / (1.0f - stickDeadZone), 1.0f);
						out.move += (magnitude / length) * stick;
					}
				}
			}
			else
			{
				InputButton &button = touch.y0 < 0.5f * window.height ? out.action : out.jump;
				button.press |= touch.state == TOUCH_STATE_PRESS;
				button.pressed |= down;
				button.release |= touch.state == TOUCH_STATE_RELEASE;
			}
		}
	}
}

bool GameStart(Engine &engine)
{
	Game &game = engine.game;

	if ( game.runState != GameStateStopped ) {
		return false;
	}

	game.runState = GameStateStarting;
	return true;
}

bool GameStop(Engine &engine)
{
	Game &game = engine.game;

	if ( game.runState == GameStateStarting ) {
		game.runState = GameStateStopped;
		return true;
	}

	if ( game.runState == GameStateRunning ) {
		game.runState = GameStateStopping;
		return true;
	}

	return false;
}

static void SnapshotPositions(Engine &engine)
{
	Scene &scene = engine.scene;
	for (u32 i = 0; i < scene.entityCount; ++i) {
		scene.entities[i].prevPosition = scene.entities[i].position;
	}
	engine.game.prevCameraPosition = engine.gfx.camera.position;
}

static void SceneRequest(Engine &engine, SceneRequestType type, const char *filepath)
{
	Game &game = engine.game;

	game.sceneRequest = type;
	StrCopyN(game.sceneRequestPath.str, filepath, MAX_PATH_LENGTH - 1);

	if ( game.runState == GameStateRunning ) {
		GameStop(engine);
		game.restartAfterSceneRequest = true;
	}
}

void SceneRequestNew(Engine &engine)
{
	SceneRequest(engine, SceneRequest_New, "");
}

#if USE_DATA_BUILD
void SceneRequestLoadTxt(Engine &engine, const char *filepath)
{
	SceneRequest(engine, SceneRequest_LoadTxt, filepath);
}
#endif

void SceneRequestLoadPackage(Engine &engine, const char *filepath)
{
	SceneRequest(engine, SceneRequest_LoadPackage, filepath);
}

ID CurrentRoomId(const Game &game)
{
	return game.roomStackDepth > 0 ? game.roomStack[game.roomStackDepth - 1] : NullID;
}

void RoomRequest(Game &game, RoomRequestType type, ID roomId)
{
	if ( type != RoomRequest_Pop && !roomId ) {
		return;
	}

	if ( game.roomRequestType != RoomRequest_None &&
	     ( game.roomRequestType != type || game.roomRequestId != roomId ) ) {
		LOG(Warning, "RoomRequest: a pending room request is replaced.\n");
	}

	game.roomRequestType = type;
	game.roomRequestId = roomId;
}

static void ApplyRoomRequest(Engine &engine)
{
	Game &game = engine.game;

	const RoomRequestType type = game.roomRequestType;
	const ID roomId = game.roomRequestId;
	if ( type == RoomRequest_None ) {
		return;
	}

	// Cleared first, so a request made by OnRoomEnter survives until the next step
	game.roomRequestType = RoomRequest_None;
	game.roomRequestId = NullID;

	bool changed = false;
	bool entered = false;

	switch (type)
	{
		case RoomRequest_Set:
		{
			const u32 stackIndex = game.roomStackDepth > 0 ? game.roomStackDepth - 1 : 0;
			game.roomStack[stackIndex] = roomId;
			game.roomStackDepth = stackIndex + 1;
			changed = entered = true;
			break;
		}
		case RoomRequest_Push:
		{
			if ( game.roomStackDepth < ROOM_STACK_SIZE ) {
				game.roomStack[game.roomStackDepth++] = roomId;
				changed = entered = true;
			} else {
				LOG(Warning, "PushRoom: the room stack is full (%u), the push is ignored.\n", ROOM_STACK_SIZE);
			}
			break;
		}
		case RoomRequest_Pop:
		{
			if ( game.roomStackDepth > 1 ) {
				game.roomStackDepth--;
				changed = true;
			} else {
				LOG(Warning, "PopRoom: no room below the current one, the pop is ignored.\n");
			}
			break;
		}
		case RoomRequest_Reset:
		{
			game.roomStack[0] = roomId;
			game.roomStackDepth = 1;
			changed = entered = true;
			break;
		}
		default:
			ASSERT(0);
	}

	if ( changed )
	{
		game.cutInterpolation = true;
		UpdateEntityActivity(engine);
	}

	if ( entered ) {
		RunScriptHooks(engine, ScriptHook_RoomEnter);
	}
}

void SceneApplyChanges(Engine &engine)
{
	Game &game = engine.game;

	if ( game.sceneRequest == SceneRequest_None ) {
		return;
	}

	SceneClean(engine);

	switch (game.sceneRequest)
	{
		case SceneRequest_New:
			SceneCreate(engine);
			break;
#if USE_DATA_BUILD
		case SceneRequest_LoadTxt:
			if ( SceneLoadTxt(engine, game.sceneRequestPath.str) ) {
				game.sceneTxtPath = game.sceneRequestPath;
			}
			break;
#endif
		case SceneRequest_LoadPackage:
			PackageOpen(engine, game.sceneRequestPath.str);
			PackageLoad(engine);
			break;
		default:;
	}

	game.sceneRequest = SceneRequest_None;

	if ( game.restartAfterSceneRequest ) {
		game.restartAfterSceneRequest = false;
		GameStart(engine);
	}
}

void GameBeginFrame(Game &game)
{
	if ( game.guiFontStackDepth > 0 )
	{
		const ID top = game.guiFontStack[game.guiFontStackDepth - 1];
		LOG(Warning, "The gui font stack still had %u font(s) at the end of the frame (top: <%s>), missing GuiPopFont.\n", game.guiFontStackDepth, Valid(top) && GetIDType(top) == ReflexID_Font ? GetFont(top).name : "not a font");
		game.guiFontStackDepth = 0;
	}

	if ( game.guiBoxStackDepth > 0 )
	{
		LOG(Warning, "The gui box stack still had %u box(es) at the end of the frame, missing GuiPopBox.\n", game.guiBoxStackDepth);
		game.guiBoxStackDepth = 0;
	}
}

void GameApplyStop(Engine &engine)
{
	Game &game = engine.game;

	if (game.runState == GameStateStopping)
	{
		RunScriptHooks(engine, ScriptHook_Stop);

		AudioStopAll(engine.audio);
		ClearParticles(engine.scene);

		game.runState = GameStateStopped;
		UpdateEntityActivity(engine);
	}
}

static bool TouchesEnabled(const Engine &engine)
{
#if PLATFORM_ANDROID
	return true;
#else
	return engine.settings.emulateTouches;
#endif
}

void GameApplyStart(Engine &engine)
{
	Game &game = engine.game;
	Scene &scene = engine.scene;

	if (game.runState == GameStateStarting)
	{
		game.accumulatedInput = {};
		game.input = {};
		game.input.touchesEnabled = TouchesEnabled(engine);
		game.guiInput = {};
		game.guiActiveId = 0;
		game.guiTouchMode = TouchesEnabled(engine);
		game.guiConsumedInput = false;
		game.deltaSeconds = SIMULATE_SECONDS;
		game.accumulatedSeconds = SIMULATE_SECONDS;
		game.stepCount = 0;

		game.roomStackDepth = 0;
		game.roomRequestType = RoomRequest_None;
		RoomRequest(game, RoomRequest_Set, scene.defaultRoomId);
		game.teleportedEntity = {};
		game.showFog = false;

		ClearParticles(engine.scene);
		StartParticles(engine.scene);
		ResetTriggers(engine.scene);
		ResetRopes(engine.scene);
		RunScriptHooks(engine, ScriptHook_Register);

		game.runState = GameStateRunning;

		RunScriptHooks(engine, ScriptHook_Start);
		ApplyRoomRequest(engine);
		RunScriptHooks(engine, ScriptHook_Commit);
		SnapshotPositions(engine);
	}
}

void GameLoop(Engine &engine, const Host &host)
{
	PROFILE_BLOCK(GameLoop);
	Game &game = engine.game;

	if (game.runState == GameStateRunning)
	{
		// Also here just in case a DLL hot-reload happens
		RunScriptHooks(engine, ScriptHook_Register);

		Touch touches[ARRAY_COUNT(host.window->touches)];
		for (u32 i = 0; i < ARRAY_COUNT(touches); ++i) {
			touches[i] = host.window->touches[i];
		}
		if ( engine.settings.emulateTouches ) {
			touches[0] = MouseAsTouch(host.window->mouse);
		}

		InputAccumulate(game.accumulatedInput, *host.gamepad, host.window->keyboard, touches);

		const bool touchesEnabled = TouchesEnabled(engine);

		// Gui
		{
			InputAccumulator frameInput = {};
			frameInput.gamepad = *host.gamepad;
			frameInput.keyboard = host.window->keyboard;
			for (u32 i = 0; i < ARRAY_COUNT(touches); ++i) {
				frameInput.touches[i] = touches[i];
			}

			GameSetInput(game.guiInput, frameInput, *host.window, engine.gfx, touchesEnabled, false);

			for (u32 i = 0; i < ARRAY_COUNT(game.guiInput.touches); ++i) {
				if ( game.guiInput.touches[i].button.press ) {
					game.guiTouchMode = true;
				}
			}
			if ( Length(game.guiInput.move) > 0.5f || game.guiInput.action.press || game.guiInput.jump.press || game.guiInput.menu.press ) {
				game.guiTouchMode = false;
			}

			RunScriptHooks(engine, ScriptHook_DrawGui);

			if ( game.guiConsumedInput ) {
				InputConsume(game.accumulatedInput);
				game.guiConsumedInput = false;
			}
		}

		game.accumulatedSeconds += engine.time.deltaSeconds;

		// Simulate loop
		while (game.accumulatedSeconds >= SIMULATE_SECONDS)
		{
			RunScriptHooks(engine, ScriptHook_Start);
			ApplyRoomRequest(engine);
			RunScriptHooks(engine, ScriptHook_Commit);

			game.deltaSeconds = SIMULATE_SECONDS;
			GameSetInput(game.input, game.accumulatedInput, *host.window, engine.gfx, touchesEnabled, true);
			SnapshotPositions(engine);

			SimulateRopes(engine.scene, SIMULATE_SECONDS);
			RunScriptHooks(engine, ScriptHook_Simulate);
			RunScriptHooks(engine, ScriptHook_Follow);
			RunTriggerHooks(engine);

			InputConsume(game.accumulatedInput);

			game.accumulatedSeconds -= SIMULATE_SECONDS;
			game.stepCount++;
		}
	}
	else
	{
		ResetRopes(engine.scene);
	}

	UpdateParticles(engine.scene, engine.time.deltaSeconds);
	AnimateSprites(engine.scene, engine.time.deltaSeconds);
}



