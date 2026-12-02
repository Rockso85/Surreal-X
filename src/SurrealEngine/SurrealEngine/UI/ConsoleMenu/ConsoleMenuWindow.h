#pragma once

#include <surrealwidgets/core/widget.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Font;

enum class ConsoleMenuAction
{
	Resume,
	NewGame,
	LoadGame,
	SaveGame,
	ExitToDashboard
};

struct ConsoleMenuResult
{
	ConsoleMenuAction Action = ConsoleMenuAction::Resume;
	int SaveSlot = -1;
};

enum class ConsoleMenuInput
{
	Up,
	Down,
	Left,
	Right,
	Confirm,
	Back
};

// Replaces Unreal's built-in UMenu screen.
//
// This is a top-level SurrealWidgets window (the same machinery the engine's own
// launcher and error dialogs use) rather than an overlay drawn into the game
// frame: GameWindow never paints child widgets, and drawing into the shared
// UCanvas did not render. A real window is the path already proven on this
// machine.
//
// The menu is deliberately NOT modal: the engine keeps running its loop (paused)
// and polls the gamepad, because a nested modal loop cannot poll XInput and the
// UWP version needs the same frame-driven shape.
class ConsoleMenuWindow : public Widget
{
public:
	struct SaveEntry
	{
		int Slot = -1;
		std::string MapName;
	};

	ConsoleMenuWindow(std::vector<SaveEntry> saves, int musicVolume, double mouseSensitivity, bool canResume, bool canSave);

	// Applied live while the player adjusts a setting; the engine persists them.
	std::function<void(int)> OnMusicVolumeChanged;
	// Asks the engine to save into a slot. Returns false if the save failed; the menu
	// stays open either way, so saving never drops the player back into the game.
	std::function<bool(int)> OnSaveRequested;
	std::function<void(float)> OnMouseSensitivityChanged;

	void HandleInput(ConsoleMenuInput input);
	bool IsFinished() const { return Finished; }
	const ConsoleMenuResult& GetResult() const { return Result; }

protected:
	void OnPaint(Canvas* canvas) override;
	bool OnMouseDown(const Point& pos, InputKey key) override;
	void OnKeyDown(InputKey key) override;
	void OnWindowKeyDown(InputKey key) override;

private:
	struct MenuItem
	{
		std::string Label;
		std::string Value;
		int Command = -1;
		int Setting = -1;
		int SaveSlot = -1;
	};

	void RebuildItems();
	void MoveSelection(int delta);
	void Adjust(int delta);
	void ActivateSelected();
	void GoBack();
	void Finish(ConsoleMenuAction action, int saveSlot = -1);
	int RowAt(const Point& pos) const;

	std::vector<SaveEntry> Saves;
	int MusicVolume = 160;
	double MouseSensitivity = 5.0;
	bool CanResume = false;
	bool CanSave = false;

	std::vector<MenuItem> Items;
	int Page = 0;
	int Selected = 0;

	std::shared_ptr<Font> TitleFont;
	std::shared_ptr<Font> RowFont;
	std::shared_ptr<Font> HintFont;

	std::string Status;
	ConsoleMenuResult Result;
	bool Finished = false;
};
