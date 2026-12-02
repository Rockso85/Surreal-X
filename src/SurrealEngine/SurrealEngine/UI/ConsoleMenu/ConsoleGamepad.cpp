#include "Precomp.h"
#include "ConsoleGamepad.h"

#include <cmath>

#if !defined(SURREAL_CONSOLE)
// The UWP backend implements the real one; desktop builds have no pad of their own here.
extern "C" void SurrealSetUwpVibration(float left, float right)
{
	(void)left;
	(void)right;
}
#endif

namespace
{
	// Both sticks are radial. The engine takes a fixed rotation rate per axis for look
	// and a speed proportional to deflection for movement, so a per-axis dead zone made a
	// diagonal push stronger than the same deflection straight ahead - and the dead region
	// a square instead of a circle. One dead circle, one rate per unit of deflection.
	void ApplyRadialDeadzone(float deadzone, float x, float y, float& outX, float& outY)
	{
		const float magnitude = std::sqrt(x * x + y * y);
		if (magnitude > deadzone)
		{
			const float scale = (magnitude - deadzone) / (1.0f - deadzone) / magnitude;
			outX = x * scale;
			outY = y * scale;
		}
		else
		{
			outX = 0.0f;
			outY = 0.0f;
		}
	}
}

void ConsoleGamepad::SetStickDeadzone(float deadzone)
{
	if (!(deadzone >= 0.02f)) deadzone = 0.02f;
	if (deadzone > 0.6f) deadzone = 0.6f;
	StickDeadzone = deadzone;
}

#if defined(_WIN32) && (!defined(WINAPI_FAMILY) || WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP))

#include <windows.h>
#include <xinput.h>
#pragma comment(lib, "xinput.lib")

namespace
{
	const float RepeatDelay = 0.42f;
	const float RepeatInterval = 0.13f;
}


ConsoleGamepadState ConsoleGamepad::Poll(float timeElapsed)
{
	ConsoleGamepadState state;

	XINPUT_STATE padState = {};
	if (XInputGetState(0, &padState) != ERROR_SUCCESS)
	{
		PreviousButtons = 0;
		HeldDirection = 0;
		RepeatTimer = 0.0f;
		return state;
	}

	const uint32_t buttons = padState.Gamepad.wButtons;
	const uint32_t pressed = buttons & ~PreviousButtons;
	PreviousButtons = buttons;

	state.Confirm = (pressed & XINPUT_GAMEPAD_A) != 0;
	state.Back = (pressed & XINPUT_GAMEPAD_B) != 0;
	state.Start = (pressed & XINPUT_GAMEPAD_START) != 0;

	const float stickX = padState.Gamepad.sThumbLX / 32768.0f;
	const float stickY = padState.Gamepad.sThumbLY / 32768.0f;
	const float lookX = padState.Gamepad.sThumbRX / 32768.0f;
	const float lookY = padState.Gamepad.sThumbRY / 32768.0f;

	state.Connected = true;
	ApplyRadialDeadzone(StickDeadzone, stickX, stickY, state.LeftX, state.LeftY);
	ApplyRadialDeadzone(StickDeadzone, lookX, lookY, state.RightX, state.RightY);

	state.JumpHeld = (buttons & XINPUT_GAMEPAD_A) != 0;
	state.LeftTrigger = padState.Gamepad.bLeftTrigger / 255.0f;
	state.RightTrigger = padState.Gamepad.bRightTrigger / 255.0f;
	state.FireHeld = padState.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD || (buttons & XINPUT_GAMEPAD_X) != 0;
	state.AltFireHeld = padState.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
	state.PrevWeaponHeld = (buttons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
	state.NextWeaponHeld = (buttons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
	state.PrevItemHeld = (buttons & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
	state.NextItemHeld = (buttons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
	state.UseItemHeld = (buttons & XINPUT_GAMEPAD_Y) != 0;
	state.TranslatorHeld = (buttons & XINPUT_GAMEPAD_BACK) != 0;
	state.DuckHeld = (buttons & XINPUT_GAMEPAD_B) != 0;

	const bool up = (buttons & XINPUT_GAMEPAD_DPAD_UP) != 0 || stickY > StickDeadzone;
	const bool down = (buttons & XINPUT_GAMEPAD_DPAD_DOWN) != 0 || stickY < -StickDeadzone;
	const bool left = (buttons & XINPUT_GAMEPAD_DPAD_LEFT) != 0 || stickX < -StickDeadzone;
	const bool right = (buttons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0 || stickX > StickDeadzone;

	int direction = 0;
	if (up) direction = 1;
	else if (down) direction = 2;
	else if (left) direction = 3;
	else if (right) direction = 4;

	if (direction == 0)
	{
		HeldDirection = 0;
		RepeatTimer = 0.0f;
	}
	else if (direction != HeldDirection)
	{
		// First press of a direction always registers.
		HeldDirection = direction;
		RepeatTimer = 0.0f;
	}
	else
	{
		// Still held: repeat after a short delay so a long list can be scrolled.
		RepeatTimer += timeElapsed;
		if (RepeatTimer >= RepeatDelay)
		{
			RepeatTimer = RepeatDelay - RepeatInterval;
		}
		else
		{
			direction = 0;
		}
	}

	state.Up = direction == 1;
	state.Down = direction == 2;
	state.Left = direction == 3;
	state.Right = direction == 4;
	return state;
}

#else

// UWP cannot use XInput. The host polls Windows.Gaming.Input and calls
// SurrealSetUwpGamepad every frame, so the engine keeps no WinRT dependency and this
// path stays identical to the XInput one above.
static SurrealGamepadSnapshot UwpSnapshot;
static bool UwpConnected = false;

extern "C" void SurrealSetUwpGamepad(const SurrealGamepadSnapshot* snapshot)
{
	if (snapshot)
	{
		UwpSnapshot = *snapshot;
		UwpConnected = true;
	}
	else
	{
		UwpConnected = false;
	}
}

namespace
{
	const float RepeatDelay = 0.42f;
	const float RepeatInterval = 0.13f;
}

ConsoleGamepadState ConsoleGamepad::Poll(float timeElapsed)
{
	ConsoleGamepadState state;

	if (!UwpConnected)
	{
		PreviousButtons = 0;
		HeldDirection = 0;
		RepeatTimer = 0.0f;
		return state;
	}

	const uint32_t buttons = UwpSnapshot.Buttons;
	const uint32_t pressed = buttons & ~PreviousButtons;
	PreviousButtons = buttons;

	state.Connected = true;
	state.Confirm = (pressed & SurrealPad_A) != 0;
	state.Back = (pressed & SurrealPad_B) != 0;
	state.Start = (pressed & SurrealPad_Start) != 0;

	ApplyRadialDeadzone(StickDeadzone, UwpSnapshot.LeftX, UwpSnapshot.LeftY, state.LeftX, state.LeftY);
	ApplyRadialDeadzone(StickDeadzone, UwpSnapshot.RightX, UwpSnapshot.RightY, state.RightX, state.RightY);

	state.JumpHeld = (buttons & SurrealPad_A) != 0;
	state.LeftTrigger = UwpSnapshot.LeftTrigger;
	state.RightTrigger = UwpSnapshot.RightTrigger;
	// Same threshold the XInput path uses (XINPUT_GAMEPAD_TRIGGER_THRESHOLD is 30/255).
	const float TriggerThreshold = 30.0f / 255.0f;
	state.FireHeld = UwpSnapshot.RightTrigger > TriggerThreshold || (buttons & SurrealPad_X) != 0;
	state.AltFireHeld = UwpSnapshot.LeftTrigger > TriggerThreshold;
	state.PrevWeaponHeld = (buttons & SurrealPad_LeftShoulder) != 0;
	state.NextWeaponHeld = (buttons & SurrealPad_RightShoulder) != 0;
	state.PrevItemHeld = (buttons & SurrealPad_DPadLeft) != 0;
	state.NextItemHeld = (buttons & SurrealPad_DPadRight) != 0;
	state.UseItemHeld = (buttons & SurrealPad_Y) != 0;
	state.TranslatorHeld = (buttons & SurrealPad_Back) != 0;
	state.DuckHeld = (buttons & SurrealPad_B) != 0;

	const float stickX = UwpSnapshot.LeftX;
	const float stickY = UwpSnapshot.LeftY;
	const bool up = (buttons & SurrealPad_DPadUp) != 0 || stickY > StickDeadzone;
	const bool down = (buttons & SurrealPad_DPadDown) != 0 || stickY < -StickDeadzone;
	const bool left = (buttons & SurrealPad_DPadLeft) != 0 || stickX < -StickDeadzone;
	const bool right = (buttons & SurrealPad_DPadRight) != 0 || stickX > StickDeadzone;

	int direction = 0;
	if (up)
		direction = 1;
	else if (down)
		direction = 2;
	else if (left)
		direction = 3;
	else if (right)
		direction = 4;

	if (direction == 0)
	{
		HeldDirection = 0;
		RepeatTimer = 0.0f;
	}
	else if (direction != HeldDirection)
	{
		HeldDirection = direction;
		RepeatTimer = 0.0f;
	}
	else
	{
		RepeatTimer += timeElapsed;
		if (RepeatTimer >= RepeatDelay)
			RepeatTimer = RepeatDelay - RepeatInterval;
		else
			direction = 0;
	}

	state.Up = direction == 1;
	state.Down = direction == 2;
	state.Left = direction == 3;
	state.Right = direction == 4;
	return state;
}

#endif
