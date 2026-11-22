#include "../../include/druid.h"

static SDL_Event evnt;
static const b8* state;
SDL_Gamepad* gamepads[GAMEPAD_MAX] = { NULL };
u32 gamepadCount = 0;

f32 xInputAxis = 0.0f;
f32 yInputAxis = 0.0f;
f32 xLookAxis = 0.0f;
f32 yLookAxis = 0.0f;

// Global flag set by editor when ImGui captures input
static b8 imguiCapturingInput = false;

// Set by the editor around game code during play (see setGameInputBlocked). While
// set, the reads game code uses (keys, mouse buttons, mouse movement, axes) report
// nothing, so input meant for the editor's own camera does not also move the game.
static b8 gameInputBlocked = false;

#define INPUT_AXIS_DEADZONE 0.2f
#define LOOK_AXIS_GAMEPAD_SCALE 18.0f

static SDL_Gamepad *getPrimaryGamepad(void)
{
	for (u32 i = 0; i < GAMEPAD_MAX; i++)
	{
		if (gamepads[i] != NULL)
			return gamepads[i];
	}

	return NULL;
}

static f32 applyAxisDeadZone(f32 value, f32 deadZone)
{
	f32 mag = fabsf(value);
	if (mag <= deadZone)
		return 0.0f;

	f32 sign = value < 0.0f ? -1.0f : 1.0f;
	f32 scaled = (mag - deadZone) / (1.0f - deadZone);
	return clamp(sign * scaled, -1.0f, 1.0f);
}

static Vec2 getPrimaryJoystickAxis(JoystickCode axis1, JoystickCode axis2)
{
	Vec2 axis = {0};
	SDL_Gamepad *pad = getPrimaryGamepad();
	if (!pad)
		return axis;

	axis.x = -(f32)SDL_GetGamepadAxis(pad, axis1) / 32767.0f;
	axis.y = -(f32)SDL_GetGamepadAxis(pad, axis2) / 32767.0f;
	axis.x = applyAxisDeadZone(axis.x, INPUT_AXIS_DEADZONE);
	axis.y = applyAxisDeadZone(axis.y, INPUT_AXIS_DEADZONE);
	return axis;
}


void initInput()
{
	// SDL_Init already called by initDisplay  do not re-init here
	state = SDL_GetKeyboardState(NULL);

	// Pump events so SDL registers any already-connected controllers
	// before we query them — without this, initial GAMEPAD_ADDED events
	// may still be queued and SDL_GetGamepads returns an empty list.
	SDL_PumpEvents();

	int connectedCount = 0;
	SDL_JoystickID *connected = SDL_GetGamepads(&connectedCount);
	if (connected)
	{
		for (int i = 0; i < connectedCount; i++)
		{
			if (gamepadCount >= GAMEPAD_MAX)
				break;

			SDL_Gamepad *gamepad = SDL_OpenGamepad(connected[i]);
			if (!gamepad)
				continue;

			for (u32 slot = 0; slot < GAMEPAD_MAX; slot++)
			{
				if (gamepads[slot] == NULL)
				{
					gamepads[slot] = gamepad;
					gamepadCount++;
					DEBUG("Gamepad connected in slot %u (id=%d)\n", slot, (int)connected[i]);
					break;
				}
			}
		}
		SDL_free(connected);
	}
	
	
}

void destroyInput()
{
	// Deliberately does NOT SDL_QuitSubSystem(EVENTS|GAMEPAD) here: a single
	// process can run multiple Application lifecycles back-to-back (the
	// Editor's hub, then the editor itself), and quitting/reiniting the SDL
	// event subsystem mid-process between them leaves event delivery to the
	// next window broken (mouse motion still works, but click events never
	// reach the app). SDL_Quit() at real process exit handles final teardown;
	// this just releases the gamepad handles so they don't leak/dangle
	// between successive Applications in the same process.
	for (u32 i = 0; i < GAMEPAD_MAX; i++)
	{
		if (gamepads[i] != NULL)
		{
			SDL_CloseGamepad(gamepads[i]);
			gamepads[i] = NULL;
		}
	}
	gamepadCount = 0;
}
void checkForGamepadConnection(SDL_Event *event)
{
	SDL_JoystickID instanceID = event->gdevice.which;

	for (u32 i = 0; i < GAMEPAD_MAX; i++)
	{
		if (gamepads[i] && SDL_GetGamepadID(gamepads[i]) == instanceID)
			return;
	}

	if (gamepadCount >= GAMEPAD_MAX)
	{
		WARN("Gamepad connected but no free slots (id=%d)", (int)instanceID);
		return;
	}

	SDL_Gamepad* gamepad = SDL_OpenGamepad(instanceID);
	if (!gamepad)
	{
		ERROR("Failed to open gamepad id=%d\n", (int)instanceID);
		return;
	}

	for (u32 i = 0; i < GAMEPAD_MAX; i++)
	{
		if (gamepads[i] == NULL)
		{
			gamepads[i] = gamepad;
			gamepadCount++;
			DEBUG("Gamepad connected in slot %u (id=%d)\n", i, (int)instanceID);
			return;
		}
	}

	SDL_CloseGamepad(gamepad);
}

void checkForGamepadRemoved(SDL_Event* event)
{
	SDL_JoystickID instanceID = event->gdevice.which;
	for (u32 i = 0; i < GAMEPAD_MAX; i++)
	{
		if (gamepads[i] && SDL_GetGamepadID(gamepads[i]) == instanceID)
		{
			DEBUG("Gamepad disconnected from slot %u (id=%d)\n", i, (int)instanceID);
			SDL_CloseGamepad(gamepads[i]);
			gamepads[i] = NULL;
			if (gamepadCount > 0)
				gamepadCount--;
			return;
		}
	}
}

// Default event pump: QUIT + gamepad hotplug only, no ImGui/editor concerns.
// Opt in by wiring app->inputProcess = processInput directly (e.g. a game
// runtime with no UI needs). Not used by the hub or editor — see
// hubProcessInput / editorProcessInput, which each pump SDL themselves.
void processInput(Application* app)
{
	SDL_PumpEvents();

	while(SDL_PollEvent(&evnt))
	{
		switch (evnt.type)
		{
			case SDL_EVENT_QUIT:
				app->state = EXIT;
				break;
			case SDL_EVENT_GAMEPAD_ADDED:
				checkForGamepadConnection(&evnt);
				break;
			case SDL_EVENT_GAMEPAD_REMOVED:
				checkForGamepadRemoved(&evnt);
				break;
			default: ;
		}
	}
}



Vec2 getKeyboardAxis()
{
	Vec2 axis = { 0 };
	
	f32 xP = isKeyDown(KEY_D) ? 1 : 0;
	f32 xN = isKeyDown(KEY_A) ? -1 : 0;

	f32 yP = isKeyDown(KEY_W) ? 1 : 0;
	f32 yN = isKeyDown(KEY_S) ? -1 : 0;

	axis.x = xP + xN;
	axis.y = yP + yN;
	axis.x = -axis.x;
	return axis;
}

Vec2 getJoystickAxis(u32 controllerID, JoystickCode axis1, JoystickCode axis2)
{
	Vec2 axis = { 0 };
	if (gameInputBlocked)
		return axis;

	SDL_Gamepad* pad = gamepads[controllerID];
	if(pad == NULL)
		return axis;

	axis.x = -SDL_GetGamepadAxis(pad, axis1);
	axis.y = -SDL_GetGamepadAxis(pad, axis2);
	axis.x /= 32767.0f;
	axis.y /= 32767.0f;
	return axis;
}

// Mouse movement since the previous frame. SDL hands the movement out only
// once: whoever asks first gets it and everyone after gets zero. So it is read
// here, once per frame, and getMouseDelta returns this copy to every caller.
static f32 s_mouseDeltaX = 0.0f;
static f32 s_mouseDeltaY = 0.0f;

void updateInputAxes(void)
{
	// Always read it, even while the UI has the mouse, so movement does not
	// pile up and arrive as one big jump later.
	SDL_GetRelativeMouseState(&s_mouseDeltaX, &s_mouseDeltaY);

	if (imguiCapturingInput)
	{
		xInputAxis = 0.0f;
		yInputAxis = 0.0f;
		xLookAxis = 0.0f;
		yLookAxis = 0.0f;
		return;
	}

	Vec2 keyboardAxis = getKeyboardAxis();
	Vec2 moveStickAxis = getPrimaryJoystickAxis(JOYSTICK_LEFT_X, JOYSTICK_LEFT_Y);
	Vec2 lookStickAxis = getPrimaryJoystickAxis(JOYSTICK_RIGHT_X, JOYSTICK_RIGHT_Y);
	f32 mouseX = 0.0f;
	f32 mouseY = 0.0f;

	getMouseDelta(&mouseX, &mouseY);

	xInputAxis = clamp(-keyboardAxis.x + -moveStickAxis.x, -1.0f, 1.0f);
	yInputAxis = clamp(keyboardAxis.y + moveStickAxis.y, -1.0f, 1.0f);

	xLookAxis = -mouseX + (lookStickAxis.x * LOOK_AXIS_GAMEPAD_SCALE);
	yLookAxis = -mouseY + (lookStickAxis.y * LOOK_AXIS_GAMEPAD_SCALE);
}

Vec2 getInputAxis(void)
{
	if (gameInputBlocked) return (Vec2){ 0.0f, 0.0f };
	return (Vec2){ xInputAxis, yInputAxis };
}

Vec2 getLookAxis(void)
{
	if (gameInputBlocked) return (Vec2){ 0.0f, 0.0f };
	return (Vec2){ xLookAxis, yLookAxis };
}

f32 getInputAxisX(void)
{
	if (gameInputBlocked) return 0.0f;
	return xInputAxis;
}

f32 getInputAxisY(void)
{
	if (gameInputBlocked) return 0.0f;
	return yInputAxis;
}

f32 getLookAxisX(void)
{
	if (gameInputBlocked) return 0.0f;
	return xLookAxis;
}

f32 getLookAxisY(void)
{
	if (gameInputBlocked) return 0.0f;
	return yLookAxis;
}



b8 isKeyDown(KeyCode key)
{
	if (gameInputBlocked)
		return false;
	state = SDL_GetKeyboardState(NULL);
	return state[key]; 
}

b8 isKeyUp(KeyCode key)
{
	if (gameInputBlocked)
		return true;
	state = SDL_GetKeyboardState(NULL);
	return !state[key]; 
}

b8 isButtonDown(u32 controllerID, ControllerCode button)
{
	if (imguiCapturingInput || gameInputBlocked)
		return false;

	SDL_Gamepad* pad = gamepads[controllerID];
	if(pad == NULL) 
	{
		DEBUG("No gamepad found at index %d\n", controllerID);
		return false; //no gamepad found
	}
	return SDL_GetGamepadButton(pad, button);
}

b8 isButtonUp(u32 controllerID, ControllerCode button)
{
	if (imguiCapturingInput || gameInputBlocked)
		return false;

	SDL_Gamepad* pad = gamepads[controllerID];
	if(pad == NULL) 
	{
		DEBUG("No gamepad found at index %d\n", controllerID);
		return false; //no gamepad found
	}
	return !SDL_GetGamepadButton(pad, button);
}



b8 isMouseDown(u32 button)
{
	if (imguiCapturingInput || gameInputBlocked)
		return false;
	return (SDL_GetMouseState(NULL,NULL) & SDL_BUTTON_MASK(button)) != 0;
}
void getMouseDelta(f32*x,f32*y)
{
	// The copy taken in updateInputAxes: the same for every caller this frame.
	if (gameInputBlocked)
	{
		if (x) *x = 0.0f;
		if (y) *y = 0.0f;
		return;
	}
	if (x) *x = s_mouseDeltaX;
	if (y) *y = s_mouseDeltaY;
}

Vec2 getMousePosition(void)
{
	f32 x = 0.0f, y = 0.0f;
	SDL_GetMouseState(&x, &y);
	return (Vec2){ x, y };
}

void setInputCaptureState(b8 captured)
{
	imguiCapturingInput = captured;
}

void setGameInputBlocked(b8 blocked)
{
	gameInputBlocked = blocked;
}

static b8 mouseCaptured = false;

void setMouseCaptured(b8 captured)
{
	if (renderer && renderer->display && renderer->display->sdlWindow)
	{
		SDL_SetWindowRelativeMouseMode(renderer->display->sdlWindow, captured);
		mouseCaptured = captured;
	}
}

b8 isMouseCaptured(void)
{
	return mouseCaptured;
}



