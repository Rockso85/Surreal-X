#pragma once

#include "RenderDevice/RenderDevice.h"

class RenderSubsystem;

// The overlay's typeface: FutureSpace, embedded as bytes and rasterised by the widget library's
// TrueType reader into one texture per pixel height. Only the console overlay draws with it.
class MenuFont
{
public:
	// False when the embedded face cannot be read; callers keep Unreal's own font then.
	static bool Available();

	// One line, laid out in canvas units: x is the left edge, y the top of the line box.
	static void Draw(RenderSubsystem& render, const std::string& text, float x, float y, float height, const vec4& color);
};
