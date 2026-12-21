#pragma once

#include "CoreMinimal.h"
#include "AudioDevice.h"
#include "AudioMixerDevice.h"
#include "Engine/Engine.h"

DECLARE_LOG_CATEGORY_EXTERN(LogHVPRecorder, Log, All);

namespace HVPRecorder
{
	/**
	 * At module startup, before the engine makes its audio device: reads -HVPRecordFPS= and -HVPRecordFFmpeg=,
	 * and with -DeterministicAudio sets the mixer's buffer to a size that divides a frame exactly.
	 */
	void PrepareForLaunch();
	/** Puts back the config PrepareForLaunch changed, once the audio device has read it. */
	void RestoreLaunchConfig();

	/** The main audio device's mixer, or null (-nosound). Every audio device is an audio mixer device in 5.x. */
	inline Audio::FMixerDevice* MainMixer()
	{
		return GEngine ? static_cast<Audio::FMixerDevice*>(GEngine->GetMainAudioDeviceRaw()) : nullptr;
	}
}
