
#include "Precomp.h"
#include "AudioDevice.h"
#if !defined(SURREAL_CONSOLE)
#include "OpenAL/OpenALAudioDevice.h"
#endif
#include "AudioPlayer/AudioPlayerDevice.h"
#include "NullAudio/NullAudioDevice.h"
#include "LauncherSettings.h"

std::unique_ptr<AudioDevice> AudioDevice::Create(int frequency, int numVoices, int musicBufferCount, int musicBufferSize)
{
#if defined(SURREAL_CONSOLE)
	// No OpenAL on the console. AudioPlayerDevice is the platform neutral software mixer; the
	// sink under it is XAudio2 in this build (Audio/XAudio2/XAudio2AudioPlayer).
	return std::make_unique<AudioPlayerDevice>();
#else
	const auto devName = LauncherSettings::Get().AudioDevice.Type;
	if (devName == AudioDeviceType::OpenAL)
		return std::make_unique<OpenALAudioDevice>(frequency, numVoices, musicBufferCount, musicBufferSize);
	else if (devName == AudioDeviceType::AudioPlayer)
		return std::make_unique<AudioPlayerDevice>();
	else
		return std::make_unique<NullAudioDevice>();
#endif
}
