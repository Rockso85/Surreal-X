#pragma once

#include "Audio/AudioPlayer/AudioPlayer.h"

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

struct IXAudio2;
struct IXAudio2MasteringVoice;
struct IXAudio2SourceVoice;

// XAudio2 output for the console. Everything above this class is platform neutral: the
// software mixer pulls 48 kHz stereo float samples through an AudioSource, and this class
// keeps one hardware voice fed with them. That is the same contract WindowsAudioPlayer
// implements with WASAPI on the desktop, so the mixer, the decoders and the 3D gains are
// shared and only the sink is new.
//
// A failure here must not take the app down: if XAudio2 cannot start, the game runs
// silently and the reason is in the log, the same as before this class existed.
class XAudio2AudioPlayer : public AudioPlayer
{
public:
	explicit XAudio2AudioPlayer(std::unique_ptr<AudioSource> source);
	~XAudio2AudioPlayer() override;

	int GetMixingFrequency() const override { return mixing_frequency; }

private:
	void Run();

	std::unique_ptr<AudioSource> source;

	IXAudio2* xaudio2 = nullptr;
	IXAudio2MasteringVoice* mastering = nullptr;
	IXAudio2SourceVoice* voice = nullptr;

	// 512 frames is ~11 ms at 48 kHz; four in flight keeps a couple of refills of slack
	// without adding noticeable latency to gunfire.
	static const int BufferFrames = 512;
	static const int BufferCount = 4;
	std::vector<std::vector<float>> buffers;
	int nextBuffer = 0;

	int mixing_frequency = 48000;

	std::thread thread;
	std::atomic<bool> stop{false};
};
