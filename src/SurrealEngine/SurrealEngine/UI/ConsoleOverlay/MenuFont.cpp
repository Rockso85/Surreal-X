#include "Precomp.h"
#include "UI/ConsoleOverlay/MenuFont.h"
#include "UI/ConsoleOverlay/FutureSpaceTtf.h"
#include "Render/RenderSubsystem.h"
#include "Packages/Engine/Resources/Level/UModel.h"

#include <core/truetypefont.h>

#include <cmath>
#include <map>
#include <memory>
#include <vector>

namespace
{
	const int FirstChar = 32;
	const int LastChar = 126;
	const int CharCount = LastChar - FirstChar + 1;
	const int AtlasPitch = 256;

	struct AtlasGlyph
	{
		int X = 0;
		int Y = 0;
		int W = 0;
		int H = 0;
		float Advance = 0.0f;
		float Bearing = 0.0f;
		float Top = 0.0f;
	};

	// One rasterised size. The pixels are palette indices equal to their coverage, so the palette
	// carries both colour and alpha: PF_Highlighted blends with the alpha, which makes the glyph
	// edges soft and lets one atlas serve any text colour.
	struct Atlas
	{
		int Width = 0;
		int Height = 0;
		float Ascent = 0.0f;
		Array<UnrealMipmap> Mips;
		Array<TextureColor> Palette;
		TextureInfo Info;
		AtlasGlyph Glyphs[CharCount];
	};

	std::unique_ptr<TrueTypeFont> FontFace;
	bool FontTried = false;
	std::map<int, std::unique_ptr<Atlas>> AtlasCache;

	TrueTypeFont* GetFace()
	{
		if (!FontTried)
		{
			FontTried = true;
			try
			{
				std::vector<uint8_t> bytes(FutureSpaceTtf, FutureSpaceTtf + FutureSpaceTtfSize);
				FontFace = std::make_unique<TrueTypeFont>(TTFDataBuffer::create(std::move(bytes)));
			}
			catch (...)
			{
				FontFace = nullptr;
			}
		}
		return FontFace.get();
	}

	// The reader rasterises three subpixel samples per pixel column; averaging them back to one
	// value gives plain grayscale coverage.
	void AverageSubpixels(const TrueTypeGlyph& glyph, std::vector<uint8_t>& out, int& outWidth)
	{
		outWidth = (glyph.width + 2) / 3;
		out.resize((size_t)outWidth * glyph.height);
		for (int y = 0; y < glyph.height; y++)
		{
			const uint8_t* src = glyph.grayscale.get() + (size_t)y * glyph.width;
			uint8_t* dst = out.data() + (size_t)y * outWidth;
			for (int x = 0; x < outWidth; x++)
			{
				int sum = 0;
				int count = 0;
				for (int s = 0; s < 3; s++)
				{
					int sx = x * 3 + s;
					if (sx < glyph.width)
					{
						sum += src[sx];
						count++;
					}
				}
				dst[x] = count > 0 ? (uint8_t)((sum + count / 2) / count) : 0;
			}
		}
	}

	Atlas* GetAtlas(int pixelHeight)
	{
		auto it = AtlasCache.find(pixelHeight);
		if (it != AtlasCache.end())
			return it->second.get();

		TrueTypeFont* face = GetFace();
		if (!face)
			return nullptr;

		std::unique_ptr<Atlas> atlas = std::make_unique<Atlas>();
		TrueTypeTextMetrics metrics = face->GetTextMetrics(pixelHeight);
		atlas->Ascent = (float)metrics.ascent;

		std::vector<uint8_t> coverage[CharCount];
		int penX = 1;
		int penY = 1;
		int rowHeight = 0;

		for (int i = 0; i < CharCount; i++)
		{
			AtlasGlyph& g = atlas->Glyphs[i];
			uint32_t index = face->GetGlyphIndex(FirstChar + i);
			if (index == 0)
				continue;

			TrueTypeGlyph glyph = face->LoadGlyph(index, pixelHeight);
			g.Advance = (float)glyph.advanceWidth / 3.0f;
			g.Bearing = (float)glyph.leftSideBearing / 3.0f;
			g.Top = (float)glyph.yOffset;
			if (!glyph.grayscale || glyph.width <= 0 || glyph.height <= 0)
				continue;

			int width = 0;
			AverageSubpixels(glyph, coverage[i], width);
			if (width <= 0 || glyph.height <= 0)
				continue;

			// Shelf packing, one pixel of gutter so bilinear sampling cannot bleed between glyphs.
			if (penX + width + 1 > AtlasPitch)
			{
				penX = 1;
				penY += rowHeight + 1;
				rowHeight = 0;
			}

			g.X = penX;
			g.Y = penY;
			g.W = width;
			g.H = glyph.height;
			penX += width + 1;
			rowHeight = std::max(rowHeight, glyph.height);
		}

		atlas->Width = AtlasPitch;
		atlas->Height = std::max(1, penY + rowHeight + 1);

		atlas->Mips.resize(1);
		UnrealMipmap& mip = atlas->Mips[0];
		mip.Width = atlas->Width;
		mip.Height = atlas->Height;
		mip.Data.resize((size_t)atlas->Width * atlas->Height);
		memset(mip.Data.data(), 0, mip.Data.size());

		for (int i = 0; i < CharCount; i++)
		{
			const AtlasGlyph& g = atlas->Glyphs[i];
			if (g.W <= 0 || g.H <= 0 || coverage[i].empty())
				continue;
			for (int y = 0; y < g.H; y++)
			{
				uint8_t* dst = mip.Data.data() + (size_t)(g.Y + y) * atlas->Width + g.X;
				memcpy(dst, coverage[i].data() + (size_t)y * g.W, (size_t)g.W);
			}
		}

		atlas->Palette.resize(256);
		for (int i = 0; i < 256; i++)
			atlas->Palette[i] = TextureColor((uint8_t)i, (uint8_t)i, (uint8_t)i, (uint8_t)i);

		atlas->Info.CacheID = (uint64_t)(uintptr_t)atlas.get();
		atlas->Info.Format = TextureFormat::P8;
		atlas->Info.USize = atlas->Width;
		atlas->Info.VSize = atlas->Height;
		atlas->Info.NumMips = 1;
		atlas->Info.Mips = atlas->Mips.data();
		atlas->Info.Palette = atlas->Palette.data();
		atlas->Info.bRealtimeChanged = true;

		Atlas* result = atlas.get();
		AtlasCache[pixelHeight] = std::move(atlas);
		return result;
	}
}

bool MenuFont::Available()
{
	return GetFace() != nullptr;
}

void MenuFont::Draw(RenderSubsystem& render, const std::string& text, float x, float y, float height, const vec4& color)
{
	const float ui = render.GetUICanvasScale();
	if (ui <= 0.0f || text.empty())
		return;

	int pixels = (int)std::lround(height * ui);
	pixels = std::max(6, std::min(pixels, 96));

	Atlas* atlas = GetAtlas(pixels);
	if (!atlas)
		return;

	// Canvas units times the UI scale is device pixels, which is what the device tile call wants.
	float penX = x * ui;
	const float lineTop = y * ui;

	for (char ch : text)
	{
		int i = (int)(unsigned char)ch - FirstChar;
		if (i < 0 || i >= CharCount)
			continue;

		const AtlasGlyph& g = atlas->Glyphs[i];
		if (g.W > 0 && g.H > 0)
		{
			render.DrawTile(atlas->Info, penX + g.Bearing, lineTop + g.Top, (float)g.W, (float)g.H,
				(float)g.X, (float)g.Y, (float)g.W, (float)g.H, 1.0f, color, vec4(0.0f), PF_Highlighted);
		}
		penX += g.Advance;
	}
}
