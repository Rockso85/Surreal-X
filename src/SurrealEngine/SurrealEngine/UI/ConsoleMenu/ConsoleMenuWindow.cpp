#include "Precomp.h"
#include "ConsoleMenuWindow.h"

#include <surrealwidgets/window/window.h>
#include <surrealwidgets/core/canvas.h>
#include <surrealwidgets/core/font.h>
#include <surrealwidgets/core/rect.h>
#include <surrealwidgets/core/colorf.h>

#include <cstdio>

namespace
{
	const Colorf BackgroundColor(0.043f, 0.055f, 0.071f, 1.0f);
	const Colorf TextColor(0.90f, 0.91f, 0.93f, 1.0f);
	const Colorf MutedColor(0.45f, 0.49f, 0.55f, 1.0f);
	const Colorf AccentColor(0.91f, 0.72f, 0.29f, 1.0f);
	const Colorf BarColor(0.91f, 0.72f, 0.29f, 0.16f);

	const double RowHeight = 68.0;
	const double RowsTop = 190.0;
	const double MarginX = 72.0;

	const int PageMain = 0;
	const int PageLoad = 1;
	const int PageSettings = 2;
	const int PageSave = 3;

	const int CommandResume = 0;
	const int CommandNewGame = 1;
	const int CommandLoadPage = 2;
	const int CommandSettingsPage = 3;
	const int CommandExit = 4;
	const int CommandLoadSlot = 5;
	const int CommandBack = 6;
	const int CommandSaveGame = 7;
	const int CommandSaveSlot = 8;

	const int SettingMusic = 0;
	const int SettingMouse = 1;

	std::string FormatSensitivity(double value)
	{
		char buffer[32];
		snprintf(buffer, sizeof(buffer), "%.1f", value);
		return buffer;
	}
}

ConsoleMenuWindow::ConsoleMenuWindow(std::vector<SaveEntry> saves, int musicVolume, double mouseSensitivity, bool canResume, bool canSave)
	: Widget(nullptr, WidgetType::Window), Saves(std::move(saves)), MusicVolume(musicVolume), MouseSensitivity(mouseSensitivity), CanResume(canResume), CanSave(canSave)
{
	SetWindowTitle("Unreal Gold");
	SetWindowResizable(false);

	TitleFont = Font::Create("Segoe UI", 44.0);
	RowFont = Font::Create("Segoe UI", 28.0);
	HintFont = Font::Create("Segoe UI", 17.0);

	if (MusicVolume < 0) MusicVolume = 0;
	if (MusicVolume > 255) MusicVolume = 255;

	Size screenSize = DisplayWindow::GetScreenSize();
	const double width = 1180.0;
	const double height = 720.0;
	SetFrameGeometry((screenSize.width - width) * 0.5, (screenSize.height - height) * 0.5, width, height);

	RebuildItems();
}

void ConsoleMenuWindow::RebuildItems()
{
	Items.clear();

	if (Page == PageMain)
	{
		if (CanResume)
			Items.push_back({ "RESUME", "", CommandResume });
		Items.push_back({ "NEW GAME", "", CommandNewGame });
		if (CanSave)
			Items.push_back({ "SAVE GAME", "", CommandSaveGame });
		Items.push_back({ "LOAD GAME", Saves.empty() ? "NO SAVES" : std::to_string(Saves.size()) + " SAVES", CommandLoadPage });
		Items.push_back({ "SETTINGS", "", CommandSettingsPage });
		Items.push_back({ "EXIT TO DASHBOARD", "", CommandExit });
	}
	else if (Page == PageLoad)
	{
		if (Saves.empty())
		{
			Items.push_back({ "NO SAVED GAMES", "", -1 });
		}
		else
		{
			for (const SaveEntry& save : Saves)
				Items.push_back({ "SLOT " + std::to_string(save.Slot + 1) + "    " + save.MapName, "", CommandLoadSlot, -1, save.Slot });
		}
		Items.push_back({ "BACK", "", CommandBack });
	}
	else if (Page == PageSave)
	{
		for (const SaveEntry& save : Saves)
			Items.push_back({ "OVERWRITE  SLOT " + std::to_string(save.Slot + 1) + "    " + save.MapName, "", CommandSaveSlot, -1, save.Slot });

		int nextSlot = 0;
		for (const SaveEntry& save : Saves)
			nextSlot = std::max(nextSlot, save.Slot + 1);
		Items.push_back({ "NEW SAVE  SLOT " + std::to_string(nextSlot + 1), "", CommandSaveSlot, -1, nextSlot });
		Items.push_back({ "BACK", "", CommandBack });
	}
	else
	{
		std::string volume = std::to_string(MusicVolume * 100 / 255) + "%";
		Items.push_back({ "MUSIC VOLUME", volume, -1, SettingMusic });
		Items.push_back({ "MOUSE SENSITIVITY", FormatSensitivity(MouseSensitivity), -1, SettingMouse });
		Items.push_back({ "BACK", "", CommandBack });
	}

	if (Selected < 0)
		Selected = 0;
	if (Selected >= (int)Items.size())
		Selected = (int)Items.size() - 1;
}

void ConsoleMenuWindow::OnPaint(Canvas* canvas)
{
	const double width = GetWidth();
	const double height = GetHeight();

	canvas->fillRect(Rect::xywh(0.0, 0.0, width, height), BackgroundColor);

	std::string title = "UNREAL GOLD";
	if (Page == PageLoad)
		title = "LOAD GAME";
	else if (Page == PageSave)
		title = "SAVE GAME";
	else if (Page == PageSettings)
		title = "SETTINGS";

	FontMetrics titleMetrics = canvas->getFontMetrics(TitleFont);
	canvas->drawText(TitleFont, Point(MarginX, 64.0 + titleMetrics.ascent), title, TextColor);
	canvas->fillRect(Rect::xywh(MarginX, 132.0, 140.0, 3.0), AccentColor);

	FontMetrics rowMetrics = canvas->getFontMetrics(RowFont);
	for (size_t i = 0; i < Items.size(); i++)
	{
		const MenuItem& item = Items[i];
		const double rowTop = RowsTop + RowHeight * (double)i;
		const bool selected = ((int)i == Selected) && (item.Command != -1 || item.Setting != -1);

		if (selected)
		{
			canvas->fillRect(Rect::xywh(MarginX - 20.0, rowTop, width - MarginX * 2.0 + 40.0, RowHeight), BarColor);
			canvas->fillRect(Rect::xywh(MarginX - 20.0, rowTop, 6.0, RowHeight), AccentColor);
		}

		const double textY = rowTop + (RowHeight - rowMetrics.height) * 0.5 + rowMetrics.ascent;
		const bool usable = (item.Command != -1 || item.Setting != -1);
		canvas->drawText(RowFont, Point(MarginX, textY), item.Label, selected ? BackgroundColor : (usable ? TextColor : MutedColor));

		if (!item.Value.empty())
		{
			Rect box = canvas->measureText(RowFont, item.Value);
			canvas->drawText(RowFont, Point(width - MarginX - box.width, textY), item.Value, selected ? BackgroundColor : MutedColor);
		}
	}

	std::string hint;
	if (Page == PageMain)
		hint = "UP / DOWN  SELECT        ENTER  CONFIRM        ESC  RESUME";
	else if (Page == PageLoad)
		hint = "UP / DOWN  SELECT        ENTER  LOAD        ESC  BACK";
	else if (Page == PageSave)
		hint = "UP / DOWN  SELECT        ENTER  SAVE        ESC  BACK";
	else
		hint = "UP / DOWN  SELECT        LEFT / RIGHT  ADJUST        ESC  BACK";

	if (!Status.empty())
	{
		FontMetrics statusMetrics = canvas->getFontMetrics(HintFont);
		canvas->drawText(HintFont, Point(MarginX, height - 96.0 + statusMetrics.ascent), Status, AccentColor);
	}

	FontMetrics hintMetrics = canvas->getFontMetrics(HintFont);
	canvas->drawText(HintFont, Point(MarginX, height - 64.0 + hintMetrics.ascent), hint, MutedColor);
}

void ConsoleMenuWindow::OnKeyDown(InputKey key)
{
	switch (key)
	{
	case InputKey::Up: HandleInput(ConsoleMenuInput::Up); break;
	case InputKey::Down: HandleInput(ConsoleMenuInput::Down); break;
	case InputKey::Left: HandleInput(ConsoleMenuInput::Left); break;
	case InputKey::Right: HandleInput(ConsoleMenuInput::Right); break;
	case InputKey::Enter:
	case InputKey::Space: HandleInput(ConsoleMenuInput::Confirm); break;
	case InputKey::Escape: HandleInput(ConsoleMenuInput::Back); break;
	default: break;
	}
}

void ConsoleMenuWindow::HandleInput(ConsoleMenuInput input)
{
	if (Finished)
		return;

	switch (input)
	{
	case ConsoleMenuInput::Up: MoveSelection(-1); break;
	case ConsoleMenuInput::Down: MoveSelection(1); break;
	case ConsoleMenuInput::Left: Adjust(-1); break;
	case ConsoleMenuInput::Right: Adjust(1); break;
	case ConsoleMenuInput::Confirm: ActivateSelected(); break;
	case ConsoleMenuInput::Back: GoBack(); break;
	}

	Update();
}

void ConsoleMenuWindow::OnWindowKeyDown(InputKey key)
{
	// Keys are handled here rather than through the widget focus chain: while the
	// menu is open this window owns every key, and routing through FocusWidget
	// meant nothing happened unless a child widget had taken focus.
	OnKeyDown(key);
}

bool ConsoleMenuWindow::OnMouseDown(const Point& pos, InputKey key)
{
	int index = RowAt(pos);
	if (index != -1)
	{
		Selected = index;
		ActivateSelected();
		Update();
	}
	return true;
}

int ConsoleMenuWindow::RowAt(const Point& pos) const
{
	if (pos.y < RowsTop)
		return -1;
	int index = (int)((pos.y - RowsTop) / RowHeight);
	if (index < 0 || index >= (int)Items.size())
		return -1;
	return index;
}

void ConsoleMenuWindow::MoveSelection(int delta)
{
	if (Items.empty())
		return;
	Selected += delta;
	if (Selected < 0) Selected = 0;
	if (Selected > (int)Items.size() - 1) Selected = (int)Items.size() - 1;
}

void ConsoleMenuWindow::Adjust(int delta)
{
	if (Page != PageSettings || Selected < 0 || Selected >= (int)Items.size())
		return;

	const MenuItem& item = Items[Selected];
	if (item.Setting == SettingMusic)
	{
		MusicVolume += delta * 16;
		if (MusicVolume < 0) MusicVolume = 0;
		if (MusicVolume > 255) MusicVolume = 255;
		if (OnMusicVolumeChanged)
			OnMusicVolumeChanged(MusicVolume);
		RebuildItems();
	}
	else if (item.Setting == SettingMouse)
	{
		MouseSensitivity += delta * 0.5;
		if (MouseSensitivity < 0.5) MouseSensitivity = 0.5;
		if (MouseSensitivity > 20.0) MouseSensitivity = 20.0;
		if (OnMouseSensitivityChanged)
			OnMouseSensitivityChanged((float)MouseSensitivity);
		RebuildItems();
	}
}

void ConsoleMenuWindow::ActivateSelected()
{
	if (Selected < 0 || Selected >= (int)Items.size())
		return;

	const MenuItem item = Items[Selected];
	switch (item.Command)
	{
	case CommandResume: Finish(ConsoleMenuAction::Resume); break;
	case CommandNewGame: Finish(ConsoleMenuAction::NewGame); break;
	case CommandSaveGame:
		Page = PageSave;
		Selected = 0;
		Status.clear();
		RebuildItems();
		break;
	case CommandSaveSlot:
	{
		const int slot = item.SaveSlot;
		const bool ok = OnSaveRequested ? OnSaveRequested(slot) : false;
		Status = ok ? "SAVED TO SLOT " + std::to_string(slot + 1) : "SAVE FAILED";
		Page = PageMain;
		Selected = 0;
		RebuildItems();
		break;
	}
	case CommandExit: Finish(ConsoleMenuAction::ExitToDashboard); break;
	case CommandLoadSlot: Finish(ConsoleMenuAction::LoadGame, item.SaveSlot); break;
	case CommandLoadPage:
		Page = PageLoad;
		Selected = 0;
		RebuildItems();
		break;
	case CommandSettingsPage:
		Page = PageSettings;
		Selected = 0;
		RebuildItems();
		break;
	case CommandBack: GoBack(); break;
	default: break;
	}
}

void ConsoleMenuWindow::GoBack()
{
	if (Page == PageMain)
	{
		Finish(ConsoleMenuAction::Resume);
		return;
	}

	Page = PageMain;
	Selected = 0;
	RebuildItems();
}

void ConsoleMenuWindow::Finish(ConsoleMenuAction action, int saveSlot)
{
	Result.Action = action;
	Result.SaveSlot = saveSlot;
	Finished = true;
	Hide();
}
