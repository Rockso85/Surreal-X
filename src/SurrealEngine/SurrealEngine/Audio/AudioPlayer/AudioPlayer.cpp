
#include "Precomp.h"
#include "AudioPlayer.h"
#include "../AudioSource.h"

#if defined(SURREAL_CONSOLE)

// The console has no WASAPI: XAudio2 feeds the same software mixer from the same source.
#include "../XAudio2/XAudio2AudioPlayer.h"

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	return std::make_unique<XAudio2AudioPlayer>(std::move(source));
}

#elif defined(WIN32)

#include "WindowsAudioPlayer.h"

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	return std::make_unique<WindowsAudioPlayer>(std::move(source));
}

#elif defined(__APPLE__)

#include <stdexcept>

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	throw std::runtime_error("Apple backend does not have AudioPlayer");
}

#else

#include "AlsaAudioPlayer.h"

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	return std::make_unique<AlsaAudioPlayer>(std::move(source));
}

#endif
