
#include "Precomp.h"
#include "D3D11TextureManager.h"
#include "D3D11RenderDevice.h"
#include "D3D11CachedTexture.h"
#include "Utils/Logger.h"
#include <d3d11.h>

D3D11TextureManager::D3D11TextureManager(D3D11RenderDevice* renderer) : renderer(renderer)
{
}

D3D11TextureManager::~D3D11TextureManager()
{
	ClearCache();
}

D3D11CachedTexture* D3D11TextureManager::GetFromCache(int masked, uint64_t cacheID)
{
	if (LastTextureResult[masked].first == cacheID && LastTextureResult[masked].second)
		return LastTextureResult[masked].second;

	LastTextureResult[masked].first = cacheID;
	LastTextureResult[masked].second = TextureCache[masked][cacheID].get();

	return LastTextureResult[masked].second;
}

void D3D11TextureManager::UpdateTextureRect(TextureInfo* info, int x, int y, int w, int h)
{
	D3D11CachedTexture* tex = GetFromCache(0, info->CacheID);
	if (tex)
	{
		renderer->Uploads->UploadTextureRect(tex, *info, x, y, w, h);
		info->bRealtimeChanged = 0;
	}
}

D3D11CachedTexture* D3D11TextureManager::GetTexture(TextureInfo* info, bool masked)
{
	if (!info)
		return GetNullTexture();

	if (info->Texture && (info->Texture->PolyFlags() & PF_Masked))
		masked = true;

	if (info->Format != TextureFormat::P8)
		masked = false;

	D3D11CachedTexture* tex = GetFromCache((int)masked, info->CacheID);
	if (!tex)
	{
		std::unique_ptr<D3D11CachedTexture>& tex2 = TextureCache[(int)masked][info->CacheID];
		tex2.reset(new D3D11CachedTexture());
		tex = tex2.get();

		// Which textures a level actually draws, and in what form. Every path here checks out on
		// inspection, so "some textures look wrong" can only be answered by naming the texture.
		if (TextureLogs < 120 && info->Texture)
		{
			TextureLogs++;
			std::string name = info->Texture->Name.ToString();
			// The average colour of the top mip, decoded on the CPU. A surface that looks like a pale
			// wash is either a pale texture or something drawn over the texture, and this tells the
			// two apart without guessing at the image.
			vec3 average(0.0f, 0.0f, 0.0f);
			if (info->NumMips > 0 && !info->Mips[0].Data.empty())
			{
				const UnrealMipmap& mip = info->Mips[0];
				if (info->Format == TextureFormat::P8 && info->Palette)
				{
					size_t count = mip.Width * mip.Height;
					double r = 0.0, g = 0.0, bl = 0.0;
					for (size_t i = 0; i < count; i++)
					{
						const TextureColor& c = info->Palette[mip.Data[i]];
						r += c.R; g += c.G; bl += c.B;
					}
					if (count > 0)
						average = vec3((float)(r / count / 255.0), (float)(g / count / 255.0), (float)(bl / count / 255.0));
				}
				else if (info->Format == TextureFormat::BC1 || info->Format == TextureFormat::BC2 || info->Format == TextureFormat::BC3)
				{
					// BC1 colour endpoints are enough for an average: every texel is one of them or
					// a blend, so the endpoints bracket the block.
					size_t blocks = (size_t)((mip.Width + 3) / 4) * ((mip.Height + 3) / 4);
					size_t stride = info->Format == TextureFormat::BC1 ? 8 : 16;
					if (mip.Data.size() >= blocks * stride)
					{
						double r = 0.0, g = 0.0, bl = 0.0;
						for (size_t i = 0; i < blocks; i++)
						{
							const uint8_t* block = mip.Data.data() + i * stride;
							uint16_t c0 = (uint16_t)(block[0] | (block[1] << 8));
							uint16_t c1 = (uint16_t)(block[2] | (block[3] << 8));
							r += ((c0 >> 11) & 31) + ((c1 >> 11) & 31);
							g += ((c0 >> 5) & 63) + ((c1 >> 5) & 63);
							bl += (c0 & 31) + (c1 & 31);
						}
						average = vec3((float)(r / blocks / 2.0 / 31.0), (float)(g / blocks / 2.0 / 63.0), (float)(bl / blocks / 2.0 / 31.0));
					}
				}
			}
			std::string line = "texture: " + name + " format " + std::to_string((int)info->Format) +
				" mips " + std::to_string(info->NumMips) +
				" palette " + (info->Palette ? "yes" : "no") +
				" masked " + (masked ? "yes" : "no") +
				" size " + std::to_string(info->USize) + "x" + std::to_string(info->VSize) +
				" scale " + std::to_string(info->UScale) +
				" avg " + std::to_string((int)(average.r * 255.0f)) + "," + std::to_string((int)(average.g * 255.0f)) + "," + std::to_string((int)(average.b * 255.0f));
			if (!info->Texture->OverrideNote.empty())
				line += " | " + info->Texture->OverrideNote;
			LogMessage(line);
		}

		renderer->Uploads->UploadTexture(tex, *info, masked);
	}
	else
	{
		if (info->bRealtimeChanged)
			UploadTexture(info, masked, tex);
	}

	float uscale = info->UScale;
	float vscale = info->VScale;
	tex->UScale = uscale;
	tex->VScale = vscale;
	tex->PanX = info->Pan.x;
	tex->PanY = info->Pan.y;
	tex->UMult = 1.0f / (uscale * info->USize);
	tex->VMult = 1.0f / (vscale * info->VSize);

	return tex;
}

void D3D11TextureManager::UploadTexture(TextureInfo* info, bool masked, D3D11CachedTexture* tex)
{
	if (info->bRealtimeChanged)
	{
		info->bRealtimeChanged = 0;
		renderer->Uploads->UploadTexture(tex, *info, masked);
	}
}

void D3D11TextureManager::ClearCache()
{
	for (auto& cache : TextureCache)
	{
		cache.clear();
	}
	for (auto& texture : LastTextureResult)
		texture = {};
	// A new map gets its own log budget: what each level uploads is the question.
	TextureLogs = 0;
}

D3D11CachedTexture* D3D11TextureManager::CreateNullTexture()
{
	NullTexture.reset(new D3D11CachedTexture());

	D3D11_TEXTURE2D_DESC texDesc = {};
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	texDesc.Width = 1;
	texDesc.Height = 1;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	texDesc.SampleDesc.Count = 1;
	texDesc.SampleDesc.Quality = 0;
	HRESULT result = renderer->Device->CreateTexture2D(&texDesc, nullptr, NullTexture->Texture.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(NullTexture) failed");

	result = renderer->Device->CreateShaderResourceView(NullTexture->Texture, nullptr, NullTexture->View.TypedInitPtr());
	ThrowIfFailed(result, "CreateShaderResourceView(NullTexture) failed");

	renderer->Uploads->UploadWhite(NullTexture->Texture);

	return NullTexture.get();
}
