
#include "Precomp.h"
#include "UTexture.h"
#include "DDSLoader.h"
#include <filesystem>
#include "Utils/Logger.h"

void UTexture::Load(ObjectStream* stream)
{
	UBitmap::Load(stream);

	int mipsCount = stream->ReadUInt8();
	UncompressedMipmaps.resize(mipsCount);
	for (UnrealMipmap& mipmap : UncompressedMipmaps)
	{
		uint32_t widthoffset = 0;
		if (stream->GetVersion() >= 63)
			widthoffset = stream->ReadInt32();
		int bytes = stream->ReadIndex();
		mipmap.Data.resize(bytes);
		stream->ReadBytes(mipmap.Data.data(), bytes);
		mipmap.Width = stream->ReadUInt32();
		mipmap.Height = stream->ReadUInt32();
		mipmap.UBits = stream->ReadUInt8();
		mipmap.VBits = stream->ReadUInt8();
	}

	if (HasProperty("bHasComp") && GetBool("bHasComp"))
	{
		mipsCount = stream->ReadUInt8();
		CompressedMipmaps.resize(mipsCount);
		for (UnrealMipmap& mipmap : CompressedMipmaps)
		{
			uint32_t widthoffset = 0;
			if (stream->GetVersion() >= 68)
				widthoffset = stream->ReadInt32();
			int bytes = stream->ReadIndex();
			mipmap.Data.resize(bytes);
			stream->ReadBytes(mipmap.Data.data(), bytes);
			mipmap.Width = stream->ReadUInt32();
			mipmap.Height = stream->ReadUInt32();
			mipmap.UBits = stream->ReadUInt8();
			mipmap.VBits = stream->ReadUInt8();
		}

		UsedFormat = (TextureFormat)GetByte("CompFormat");
		UsedMipmaps = CompressedMipmaps;
	}
	else
	{
		UsedFormat = (TextureFormat)GetByte("Format");
		UsedMipmaps = UncompressedMipmaps;
	}
}

void UTexture::Save(PackageStreamWriter* stream)
{
	UBitmap::Save(stream);

	stream->WriteUInt8((uint8_t)UncompressedMipmaps.size());
	for (const UnrealMipmap& mipmap : UncompressedMipmaps)
	{
		if (stream->GetVersion() >= 63)
			stream->BeginSkipOffset();
		stream->WriteIndex((int)mipmap.Data.size());
		stream->WriteBytes(mipmap.Data.data(), (int)mipmap.Data.size());
		if (stream->GetVersion() >= 63)
			stream->EndSkipOffset();
		stream->WriteUInt32(mipmap.Width);
		stream->WriteUInt32(mipmap.Height);
		stream->WriteUInt8(mipmap.UBits);
		stream->WriteUInt8(mipmap.VBits);
	}

	if (HasProperty("bHasComp") && GetBool("bHasComp"))
	{
		stream->WriteUInt8((uint8_t)CompressedMipmaps.size());
		for (UnrealMipmap& mipmap : CompressedMipmaps)
		{
			if (stream->GetVersion() >= 68)
				stream->BeginSkipOffset();
			stream->WriteIndex((int)mipmap.Data.size());
			stream->WriteBytes(mipmap.Data.data(), (int)mipmap.Data.size());
			if (stream->GetVersion() >= 68)
				stream->EndSkipOffset();
			stream->WriteUInt32(mipmap.Width);
			stream->WriteUInt32(mipmap.Height);
			stream->WriteUInt8(mipmap.UBits);
			stream->WriteUInt8(mipmap.VBits);
		}
	}
}

void UTexture::Update(float elapsed)
{
	if (!Primed)
	{
		// Fire textures needs to run for a bit before showing them for the first time
		for (int i = 0, count = PrimeCount(); i < count; i++)
		{
			TextureModified = false;
			UpdateFrame();
		}
		PrimeCurrent() = PrimeCount();
		Primed = true;
	}

	float maxFrameRate = MaxFrameRate();
	if (maxFrameRate <= 0.0f)
		maxFrameRate = 25.0f; // Original game wasn't designed for 240 hz monitors!

	Accumulator() += elapsed;

	float animationSpeed = 1.0f / maxFrameRate;
	for (int iteration = 0; Accumulator() > animationSpeed; iteration++)
	{
		UpdateFrame();
		Accumulator() -= animationSpeed;
		if (iteration == 10)
		{
			Accumulator() = 0.0f;
			break;
		}
	}
}

void UTexture::UpdateFrame()
{
	// Loop textures
	UTexture* cur = AnimCurrent();
	if (!cur) cur = this;
	cur = cur->AnimNext();
	if (!cur) cur = this;
	AnimCurrent() = cur;
}


static bool PackFormat(dds::Format format, TextureFormat& out)
{
	switch (format)
	{
	case dds::Format::BC1: out = TextureFormat::BC1; return true;
	case dds::Format::BC2: out = TextureFormat::BC2; return true;
	case dds::Format::BC3: out = TextureFormat::BC3; return true;
	case dds::Format::BC4: out = TextureFormat::BC4; return true;
	case dds::Format::BC5: out = TextureFormat::BC5; return true;
	case dds::Format::BC7: out = TextureFormat::BC7; return true;
	case dds::Format::BGRA8: out = TextureFormat::BGRA8; return true;
	default: return false;
	}
}

static bool LoadPackMipmaps(const std::string& path, Array<UnrealMipmap>& mipmaps, TextureFormat& format, int& sizeU, int& sizeV)
{
	dds::Image image;
	std::string error;
	if (!dds::Load(path, image, error) || image.Mips.empty())
		return false;

	TextureFormat packFormat = TextureFormat::P8;
	if (!PackFormat(image.Format, packFormat))
		return false;

	mipmaps.resize((int)image.Mips.size());
	for (size_t i = 0; i < image.Mips.size(); i++)
	{
		UnrealMipmap& mip = mipmaps[(int)i];
		mip.Width = image.Mips[i].Width;
		mip.Height = image.Mips[i].Height;
		mip.UBits = 0;
		mip.VBits = 0;
		mip.Data.resize(image.Mips[i].Data.size());
		if (!image.Mips[i].Data.empty())
			memcpy(mip.Data.data(), image.Mips[i].Data.data(), image.Mips[i].Data.size());
	}

	format = packFormat;
	sizeU = image.Mips[0].Width;
	sizeV = image.Mips[0].Height;
	return true;
}

void UTexture::ApplyTextureOverrides(const std::string& gameRootFolder)
{
	// Texture pack loading is switched off with the normal and height maps it feeds.
	constexpr bool PackOverridesEnabled = false;
	if (!PackOverridesEnabled)
		return;

	if (OverridesResolved)
		return;
	OverridesResolved = true;

	if (gameRootFolder.empty() || !package || exportIndex == 0)
		return;

	// GetExportName returns "<Package>.<Group>...<Name>", which is exactly the directory
	// layout the DirectX 11 texture packs use: Textures/Ancient/Wall/BRIXK3.dds.
	std::string exportName = package->GetExportName((int)exportIndex);
	std::string relative;
	for (char c : exportName)
	{
		if (c == '.' || c == (char)92)
			relative += '/';
		else
			relative += c;
	}

	std::string root = gameRootFolder;
	while (!root.empty() && (root.back() == '/' || root.back() == (char)92))
		root.pop_back();
	if (root.empty())
		return;

	const std::string base = root + "/Textures/" + relative;
	std::error_code ec;

	if (std::filesystem::exists(base + ".bump.dds", ec))
		BumpMapPath = base + ".bump.dds";
	if (std::filesystem::exists(base + ".height.dds", ec))
		HeightMapPath = base + ".height.dds";

	bool haveBump = !BumpMapPath.empty() && LoadPackMipmaps(BumpMapPath, BumpMipmaps, BumpFormat, BumpSizeU, BumpSizeV);
	bool haveHeight = !HeightMapPath.empty() && LoadPackMipmaps(HeightMapPath, HeightMipmaps, HeightFormat, HeightSizeU, HeightSizeV);

	std::string note;
	if (haveBump)
		note += " bump";
	if (haveHeight)
		note += " height";

	dds::Image image;
	std::string error;
	if (!std::filesystem::exists(base + ".dds", ec) || !dds::Load(base + ".dds", image, error))
	{
		if (!note.empty())
			OverrideNote = "Texture pack: " + exportName + " has" + note + " map(s)";
		return;
	}

	TextureFormat format = TextureFormat::P8;
	if (!PackFormat(image.Format, format) || image.Mips.empty())
		return;

	UsedMipmaps.resize((int)image.Mips.size());
	for (size_t i = 0; i < image.Mips.size(); i++)
	{
		UnrealMipmap& mip = UsedMipmaps[(int)i];
		mip.Width = image.Mips[i].Width;
		mip.Height = image.Mips[i].Height;
		mip.UBits = 0;
		mip.VBits = 0;
		mip.Data.resize(image.Mips[i].Data.size());
		if (!image.Mips[i].Data.empty())
			memcpy(mip.Data.data(), image.Mips[i].Data.data(), image.Mips[i].Data.size());
	}
	UsedFormat = format;
	DDSBaseApplied = true;

	OverrideNote = "Texture pack: " + exportName + " <- " + dds::FormatName(image.Format) + " " +
		std::to_string(image.Mips[0].Width) + "x" + std::to_string(image.Mips[0].Height) + ", " +
		std::to_string((int)image.Mips.size()) + " mip(s)" + note;
}
