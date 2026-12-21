using UnrealBuildTool;

/**
 * HVPRecorder: background gameplay recording. The game's own back buffer is read back without dropping
 * frames and piped to ffmpeg; the sound comes from the main submix, mixed by the non-realtime renderer a
 * frame at a time. Win64 only and never in Shipping (see HVPRecorder.uplugin).
 */
public class HVPRecorder : ModuleRules
{
	public HVPRecorder(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine",
			// UHVPRecorderSettings (Project Settings > Plugins > HVP Recorder) is a UDeveloperSettings.
			"DeveloperSettings",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// The game viewport's window, and the sync test's flash.
			"Slate", "SlateCore",
			// FlushRenderingCommands.
			"RenderCore",
			// FFrameGrabber: reads the back buffer as it's presented, blocking rather than dropping frames.
			"MovieSceneCapture",
			// The main submix's recording and the mixer platform.
			"AudioMixer", "AudioMixerCore",
			// -DeterministicAudio's renderer, which the recorder drives a frame at a time.
			"NonRealtimeAudioRenderer",
			// FHVPRecorderMediaClock: movies kept on the game clock.
			"Media", "MediaAssets", "MediaUtils",
			// The status file a launcher reads (-HVPRecordStatus).
			"Json",
		});
	}
}
