#pragma once

// Minimal DDS reader for the texture override packs used by Unreal Gold and UT99
// (the DirectX 11 renderer packs store Textures/<Package>/<Group>/<Name>.dds,
// <Name>.bump.dds and <Name>.height.dds).
//
// Header-only and free of engine types so it can be unit tested on its own.

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace dds
{
	enum class Format
	{
		Unknown,
		BC1,
		BC2,
		BC3,
		BC4,
		BC5,
		BC7,
		BGRA8
	};

	struct MipLevel
	{
		int Width = 0;
		int Height = 0;
		std::vector<uint8_t> Data;
	};

	struct Image
	{
		Format Format = Format::Unknown;
		std::vector<MipLevel> Mips;
	};

	inline const char* FormatName(Format format)
	{
		switch (format)
		{
		case Format::BC1: return "BC1";
		case Format::BC2: return "BC2";
		case Format::BC3: return "BC3";
		case Format::BC4: return "BC4";
		case Format::BC5: return "BC5";
		case Format::BC7: return "BC7";
		case Format::BGRA8: return "BGRA8";
		default: return "unknown";
		}
	}

	namespace detail
	{
		inline uint32_t ReadU32(const uint8_t* data, size_t offset)
		{
			return (uint32_t)data[offset] | ((uint32_t)data[offset + 1] << 8) | ((uint32_t)data[offset + 2] << 16) | ((uint32_t)data[offset + 3] << 24);
		}

		inline bool IsBlockFormat(Format format)
		{
			return format == Format::BC1 || format == Format::BC2 || format == Format::BC3 ||
				format == Format::BC4 || format == Format::BC5 || format == Format::BC7;
		}

		inline int BlockBytes(Format format)
		{
			// BC1 and BC4 are 8 bytes per 4x4 block; every other compressed format is 16.
			return (format == Format::BC1 || format == Format::BC4) ? 8 : 16;
		}

		inline size_t MipSize(Format format, int width, int height)
		{
			if (width < 1) width = 1;
			if (height < 1) height = 1;
			if (IsBlockFormat(format))
				return (size_t)((width + 3) / 4) * (size_t)((height + 3) / 4) * (size_t)BlockBytes(format);
			return (size_t)width * (size_t)height * 4;
		}

		inline Format FromDxgiFormat(uint32_t dxgi)
		{
			switch (dxgi)
			{
			case 71: case 72: return Format::BC1;
			case 74: case 75: return Format::BC2;
			case 77: case 78: return Format::BC3;
			case 80: case 81: return Format::BC4;
			case 83: case 84: return Format::BC5;
			case 98: case 99: return Format::BC7;
			case 87: case 88: return Format::BGRA8;
			case 28: case 29: return Format::BGRA8; // R8G8B8A8, swizzled after reading
			default: return Format::Unknown;
			}
		}
	}

	inline bool Parse(const uint8_t* data, size_t size, Image& image, std::string& error)
	{
		image = Image();

		if (size < 128 || std::memcmp(data, "DDS ", 4) != 0)
		{
			error = "not a DDS file";
			return false;
		}

		const uint32_t height = detail::ReadU32(data, 12);
		const uint32_t width = detail::ReadU32(data, 16);
		uint32_t mipCount = detail::ReadU32(data, 28);
		const uint32_t pfFlags = detail::ReadU32(data, 80);
		const uint32_t fourCC = detail::ReadU32(data, 84);
		const uint32_t rgbBitCount = detail::ReadU32(data, 88);

		if (width == 0 || height == 0 || width > 16384 || height > 16384)
		{
			error = "invalid dimensions";
			return false;
		}

		size_t offset = 128;
		Format format = Format::Unknown;
		bool swizzleRGBA = false;

		if ((pfFlags & 0x4) != 0) // DDPF_FOURCC
		{
			char cc[5] = { (char)(fourCC & 0xff), (char)((fourCC >> 8) & 0xff), (char)((fourCC >> 16) & 0xff), (char)((fourCC >> 24) & 0xff), 0 };
			if (std::memcmp(cc, "DXT1", 4) == 0) format = Format::BC1;
			else if (std::memcmp(cc, "DXT2", 4) == 0) format = Format::BC2;
			else if (std::memcmp(cc, "DXT3", 4) == 0) format = Format::BC2;
			else if (std::memcmp(cc, "DXT4", 4) == 0) format = Format::BC3;
			else if (std::memcmp(cc, "DXT5", 4) == 0) format = Format::BC3;
			else if (std::memcmp(cc, "ATI1", 4) == 0) format = Format::BC4;
			else if (std::memcmp(cc, "BC4U", 4) == 0) format = Format::BC4;
			else if (std::memcmp(cc, "ATI2", 4) == 0) format = Format::BC5;
			else if (std::memcmp(cc, "BC5U", 4) == 0) format = Format::BC5;
			else if (std::memcmp(cc, "DX10", 4) == 0)
			{
				if (size < 148)
				{
					error = "truncated DX10 header";
					return false;
				}
				const uint32_t dxgi = detail::ReadU32(data, 128);
				format = detail::FromDxgiFormat(dxgi);
				swizzleRGBA = (dxgi == 28 || dxgi == 29);
				offset = 148;
			}

			if (format == Format::Unknown)
			{
				error = std::string("unsupported fourCC ") + cc;
				return false;
			}
		}
		else if ((pfFlags & 0x40) != 0) // DDPF_RGB
		{
			if (rgbBitCount != 32)
			{
				error = "only 32-bit uncompressed DDS is supported";
				return false;
			}
			const uint32_t rMask = detail::ReadU32(data, 92);
			const uint32_t gMask = detail::ReadU32(data, 96);
			const uint32_t bMask = detail::ReadU32(data, 100);
			format = Format::BGRA8;
			// A8R8G8B8 is already laid out as B,G,R,A in memory. The mask tells us if it is
			// actually R8G8B8A8, which has to be swapped.
			swizzleRGBA = (rMask == 0x000000ffu && bMask == 0x00ff0000u);
			(void)gMask;
		}
		else
		{
			error = "unsupported pixel format";
			return false;
		}

		if (mipCount == 0)
			mipCount = 1;
		if (mipCount > 20)
			mipCount = 20;

		image.Format = format;

		int mipWidth = (int)width;
		int mipHeight = (int)height;
		for (uint32_t i = 0; i < mipCount; i++)
		{
			const size_t mipSize = detail::MipSize(format, mipWidth, mipHeight);
			if (mipSize == 0 || offset + mipSize > size)
			{
				if (image.Mips.empty())
				{
					error = "truncated mip data";
					return false;
				}
				break; // keep the levels that are complete
			}

			MipLevel mip;
			mip.Width = mipWidth;
			mip.Height = mipHeight;
			mip.Data.resize(mipSize);
			std::memcpy(mip.Data.data(), data + offset, mipSize);
			offset += mipSize;

			if (swizzleRGBA)
			{
				for (size_t p = 0; p + 3 < mip.Data.size(); p += 4)
					std::swap(mip.Data[p], mip.Data[p + 2]);
			}

			image.Mips.push_back(std::move(mip));

			mipWidth = mipWidth > 1 ? mipWidth / 2 : 1;
			mipHeight = mipHeight > 1 ? mipHeight / 2 : 1;
		}

		return !image.Mips.empty();
	}

	inline bool Load(const std::string& path, Image& image, std::string& error)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
		{
			error = "cannot open " + path;
			return false;
		}

		file.seekg(0, std::ios::end);
		std::streamoff length = file.tellg();
		if (length <= 0 || length > (std::streamoff)(256 * 1024 * 1024))
		{
			error = "invalid file size";
			return false;
		}
		file.seekg(0, std::ios::beg);

		std::vector<uint8_t> bytes((size_t)length);
		if (!file.read((char*)bytes.data(), length))
		{
			error = "short read";
			return false;
		}

		return Parse(bytes.data(), bytes.size(), image, error);
	}
}
