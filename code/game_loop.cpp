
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

static void GameSetInputAxis(float2 &axis, const Keyboard &keyboard, Key keyLeft, Key keyRight, Key keyDown, Key keyUp, float2 gamepadAxis)
{
	axis.x -= KeyPressed(keyboard, keyLeft) ? 1.0f : 0.0f;
	axis.x += KeyPressed(keyboard, keyRight) ? 1.0f : 0.0f;
	axis.y -= KeyPressed(keyboard, keyDown) ? 1.0f : 0.0f;
	axis.y += KeyPressed(keyboard, keyUp) ? 1.0f : 0.0f;

	axis += gamepadAxis;
}

static void GameSetInputButton(InputButton &button, const Keyboard &keyboard, Key keyboardKey, ButtonState gamepadButton)
{
	button.press |= KeyPress(keyboard, keyboardKey);
	button.pressed |= KeyPressed(keyboard, keyboardKey);
	button.release |= KeyRelease(keyboard, keyboardKey);

	button.press |= ButtonPress(gamepadButton);
	button.pressed |= ButtonPressed(gamepadButton);
	button.release |= ButtonRelease(gamepadButton);
}

static void GameSetInput(GameInput &out, const InputAccumulator &input, const Window &window, const Graphics &gfx, bool touchesEnabled, bool virtualControls)
{
	const Keyboard &keyboard = input.keyboard;
	const Gamepad &gamepad = input.gamepad;

	out = {};
	out.touchesEnabled = touchesEnabled;

	GameSetInputAxis(out.move, keyboard, K_A, K_D, K_S, K_W, gamepad.leftAxis);
	GameSetInputButton(out.jump, keyboard, K_SPACE, gamepad.a);
	GameSetInputButton(out.action, keyboard, K_RETURN, gamepad.x);
	GameSetInputButton(out.menu, keyboard, K_ESCAPE, gamepad.start);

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

static void EnterTransitionPhase(Game &game, TransitionPhase phase)
{
	const Transition &transition = game.transition;
	game.transitionPhase = phase;

	if ( phase == TransitionPhase_Out ) {
		MusicFade(transition.coveredMusicVolume, transition.outSeconds * (1.0f - game.transitionAmount));
	} else if ( phase == TransitionPhase_Covered ) {
		game.transitionCoveredSecondsLeft = transition.coveredSeconds;
	} else if ( phase == TransitionPhase_In ) {
		MusicFade(transition.musicVolume, transition.inSeconds * game.transitionAmount);
	}
}

void RoomRequest(Game &game, RoomRequestType type, ID roomId, const Transition &transition)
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

	if ( transition.type != Transition_None ) {
		game.transition = transition;
		EnterTransitionPhase(game, TransitionPhase_Out);
	}
}

static bool CanApplyRoomRequest(const Game &game)
{
	const bool hasRequest = game.roomRequestType != RoomRequest_None;
	const bool hasRoom = game.roomStackDepth > 0;
	const bool isCovering = game.transitionPhase == TransitionPhase_Out;
	return hasRequest && ( !hasRoom || !isCovering );
}

static void ApplyRoomRequest(Engine &engine)
{
	Game &game = engine.game;

	if ( !CanApplyRoomRequest(game) ) {
		return;
	}

	const RoomRequestType type = game.roomRequestType;
	const ID roomId = game.roomRequestId;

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

static void BlockInput(GameInput &input)
{
	const bool touchesEnabled = input.touchesEnabled;
	input = {};
	input.touchesEnabled = touchesEnabled;
}

static void AdvanceTransition(Game &game)
{
	game.prevTransitionAmount = game.transitionAmount;

	if (game.transitionPhase == TransitionPhase_In && game.roomRequestType != RoomRequest_None)
	{
		EnterTransitionPhase(game, TransitionPhase_Out);
	}

	if (game.transitionPhase == TransitionPhase_Out)
	{
		const f32 outSeconds = game.transition.outSeconds;
		game.transitionAmount += outSeconds > 0.0f ? SIMULATE_SECONDS / outSeconds : 1.0f;

		if (game.transitionAmount >= 1.0f)
		{
			game.transitionAmount = 1.0f;
			EnterTransitionPhase(game, TransitionPhase_Covered);
		}
	}
	else if (game.transitionPhase == TransitionPhase_Covered)
	{
		game.transitionCoveredSecondsLeft -= SIMULATE_SECONDS;
		if ( game.transitionCoveredSecondsLeft <= 0.0f )
		{
			EnterTransitionPhase(game, TransitionPhase_In);
		}
	}
	else if (game.transitionPhase == TransitionPhase_In)
	{
		const f32 inSeconds = game.transition.inSeconds;
		game.transitionAmount -= inSeconds > 0.0f ? SIMULATE_SECONDS / inSeconds : 1.0f;

		if (game.transitionAmount <= 0.0f)
		{
			game.transitionAmount = 0.0f;
			EnterTransitionPhase(game, TransitionPhase_Idle);
		}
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

void GameBeginFrame(Engine &engine, const Host &host)
{
	Game &game = engine.game;

#if !USE_EDITOR
	game.paused = !host.hasFocus;
#endif

	if ( !game.paused ) // Otherwise the gui of the last frame is drawn again
	{
		engine.gfx.guiVertexCount = 0;
		engine.gfx.guiBatchCount = 0;
	}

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
		game.guiActiveId = nullptr;
		game.guiTouchMode = TouchesEnabled(engine);
		game.guiConsumedInput = false;
		game.deltaSeconds = SIMULATE_SECONDS;
		game.accumulatedSeconds = SIMULATE_SECONDS;
		game.stepCount = 0;

		game.roomStackDepth = 0;
		game.roomRequestType = RoomRequest_None;
		RoomRequest(game, RoomRequest_Set, scene.defaultRoomId);
		game.transition = {};
		game.transitionPhase = TransitionPhase_Idle;
		game.transitionAmount = 0.0f;
		game.prevTransitionAmount = 0.0f;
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

	if ( game.paused )
	{
		game.accumulatedInput = {}; // The releases while paused are missed, and would leave keys and touches held
		return;
	}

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

			if ( game.transitionPhase != TransitionPhase_Idle ) {
				BlockInput(game.guiInput);
				game.guiActiveId = nullptr; // A button touched before the transition would click on its release after it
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
			AdvanceTransition(game);
			ApplyRoomRequest(engine);
			RunScriptHooks(engine, ScriptHook_Commit);

			game.deltaSeconds = SIMULATE_SECONDS;
			GameSetInput(game.input, game.accumulatedInput, *host.window, engine.gfx, touchesEnabled, true);
			if ( game.transitionPhase != TransitionPhase_Idle ) {
				BlockInput(game.input);
			}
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



