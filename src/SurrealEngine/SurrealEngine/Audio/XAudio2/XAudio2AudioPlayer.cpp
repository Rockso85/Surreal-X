#include "Precomp.h"
#include "XAudio2AudioPlayer.h"
#include "Audio/AudioSource.h"
#include "Utils/Logger.h"

#include <xaudio2.h>
#include <chrono>

XAudio2AudioPlayer::XAudio2AudioPlayer(std::unique_ptr<AudioSource> source) : source(std::move(source))
{
	HRESULT result = XAudio2Create(&xaudio2, 0, XAUDIO2_DEFAULT_PROCESSOR);
	if (FAILED(result))
	{
		LogMessage("XAudio2: XAudio2Create failed (" + std::to_string((unsigned int)result) + "), audio stays silent");
		return;
	}

	result = xaudio2->CreateMasteringVoice(&mastering, 2, mixing_frequency);
	if (FAILED(result))
	{
		LogMessage("XAudio2: CreateMasteringVoice failed (" + std::to_string((unsigned int)result) + "), audio stays silent");
		return;
	}

	// The mixer already runs at the rate this player reports, so this is only a guard for
	// any other source that might be handed in.
	if (this->source && this->source->GetFrequency() != mixing_frequency)
		this->source = AudioSource::CreateResampler(mixing_frequency, std::move(this->source));

	WAVEFORMATEX format = {};
	format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
	format.nChannels = 2;
	format.nSamplesPerSec = (DWORD)mixing_frequency;
	format.wBitsPerSample = 32;
	format.nBlockAlign = (WORD)(format.nChannels * sizeof(float));
	format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

	result = xaudio2->CreateSourceVoice(&voice, &format, 0, XAUDIO2_DEFAULT_FREQ_RATIO);
	if (FAILED(result))
	{
		LogMessage("XAudio2: CreateSourceVoice failed (" + std::to_string((unsigned int)result) + "), audio stays silent");
		return;
	}

	voice->Start(0);
	buffers.resize(BufferCount, std::vector<float>(BufferFrames * 2, 0.0f));
	thread = std::thread(&XAudio2AudioPlayer::Run, this);
	LogMessage("XAudio2: output started at " + std::to_string(mixing_frequency) + " Hz, " + std::to_string(BufferCount) + " x " + std::to_string(BufferFrames) + " frames");
}

XAudio2AudioPlayer::~XAudio2AudioPlayer()
{
	stop = true;
	if (thread.joinable())
		thread.join();

	if (voice)
	{
		voice->Stop(0);
		voice->FlushSourceBuffers();
		voice->DestroyVoice();
		voice = nullptr;
	}
	if (mastering)
	{
		mastering->DestroyVoice();
		mastering = nullptr;
	}
	if (xaudio2)
	{
		xaudio2->Release();
		xaudio2 = nullptr;
	}
}

void XAudio2AudioPlayer::Run()
{
	const size_t floats = (size_t)BufferFrames * 2;

	while (!stop)
	{
		XAUDIO2_VOICE_STATE state = {};
		voice->GetState(&state);

		if (state.BuffersQueued >= (UINT32)BufferCount)
		{
			// Let the hardware drain a buffer. One buffer is ~11 ms, so a short sleep keeps
			// the latency low without burning a core on polling.
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
			continue;
		}

		// BuffersQueued is below BufferCount, so the slot being overwritten has already
		// been played: submissions and slots both advance in the same ring order.
		float* data = buffers[nextBuffer].data();
		nextBuffer = (nextBuffer + 1) % BufferCount;

		size_t written = 0;
		if (source)
			written = source->ReadSamples(data, floats);
		for (size_t i = written; i < floats; i++)
			data[i] = 0.0f;

		XAUDIO2_BUFFER buffer = {};
		buffer.AudioBytes = (UINT32)(floats * sizeof(float));
		buffer.pAudioData = (const BYTE*)data;
		voice->SubmitSourceBuffer(&buffer);
	}
}
