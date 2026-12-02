#pragma once

#include <cstdint>

struct ConsoleGamepadState
{
	// Menu navigation: press edges, plus held repeat for directions.
	bool Up = false;
	bool Down = false;
	bool Left = false;
	bool Right = false;
	bool Confirm = false;
	bool Back = false;
	bool Start = false;

	// Gameplay: analog sticks (-1..1, deadzone already removed) and held buttons.
	bool Connected = false;
	float LeftX = 0.0f;
	float LeftY = 0.0f;
	float RightX = 0.0f;
	float RightY = 0.0f;
	bool JumpHeld = false;
	bool FireHeld = false;
	bool AltFireHeld = false;
	// Raw trigger travel (0..1), kept for diagnostics.
	float LeftTrigger = 0.0f;
	float RightTrigger = 0.0f;
	bool PrevWeaponHeld = false;   // LB
	bool PrevItemHeld = false;     // D-pad left
	bool NextItemHeld = false;     // D-pad right
	bool UseItemHeld = false;      // Y
	bool TranslatorHeld = false;   // View / Back
	bool NextWeaponHeld = false;   // RB
	bool DuckHeld = false;
};

// The UWP host cannot use XInput inside an AppContainer, so it polls
// Windows.Gaming.Input and pushes one plain-data snapshot per frame. Plain data
// because the host is WinRT code that never includes the engine's headers.
struct SurrealGamepadSnapshot
{
	uint32_t Buttons = 0;
	float LeftX = 0.0f;
	float LeftY = 0.0f;
	float RightX = 0.0f;
	float RightY = 0.0f;
	float LeftTrigger = 0.0f;
	float RightTrigger = 0.0f;
};

enum SurrealGamepadButton : uint32_t
{
	SurrealPad_A = 1u << 0,
	SurrealPad_B = 1u << 1,
	SurrealPad_X = 1u << 2,
	SurrealPad_Y = 1u << 3,
	SurrealPad_LeftShoulder = 1u << 4,
	SurrealPad_RightShoulder = 1u << 5,
	SurrealPad_Start = 1u << 6,
	SurrealPad_Back = 1u << 7,
	SurrealPad_DPadUp = 1u << 8,
	SurrealPad_DPadDown = 1u << 9,
	SurrealPad_DPadLeft = 1u << 10,
	SurrealPad_DPadRight = 1u << 11,
};

// Called by the host every frame; nullptr means the pad went away.
extern "C" void SurrealSetUwpGamepad(const SurrealGamepadSnapshot* snapshot);

// Rumble, 0..1 per motor. The host owns the pad object, so the engine hands it the motor
// speeds and the host applies them; desktop builds stub this out.
extern "C" void SurrealSetUwpVibration(float left, float right);

// Polls the first gamepad once per frame.
//
// Buttons report press edges (A / B / Start), directions report both the edge and
// a held repeat, which is what a list-based console menu needs. On UWP the XInput
// path is compiled out; that platform needs Windows.Gaming.Input instead.
class ConsoleGamepad
{
public:
	ConsoleGamepadState Poll(float timeElapsed);

	// Radial deadzone for both sticks. Exposed because worn pads drift, and the menu
	// offers it as a setting; 0.22 is what this shipped with.
	void SetStickDeadzone(float deadzone);

private:
	float StickDeadzone = 0.22f;
	uint32_t PreviousButtons = 0;
	int HeldDirection = 0;
	float RepeatTimer = 0.0f;
};
