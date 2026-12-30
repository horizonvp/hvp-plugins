#pragma once

#include "CoreMinimal.h"
#include "Tasks/Pipe.h"
#include <atomic>

class FFrameGrabber;
class FSceneViewport;

/**
 * One take. Video: the game viewport's back buffer, read back by an FFrameGrabber as each frame is presented
 * (the render thread waits rather than drop a frame), piped as raw BGRA to an ffmpeg encoder on a worker
 * thread. Sound: the main submix's own recording, started on the take's first frame, written as a WAV and
 * muxed in when the take ends.
 *
 * Frame N of the take is the frame drawn N frames after the first; its sound is the slice mixed at the end
 * of that same frame. With a fixed clock both are N / FPS seconds in, so they line up by construction.
 */
class FHVPRecorderTake
{
public:
	struct FSettings
	{
		/** The finished .mp4. */
		FString File;
		FString FFmpeg;
		int32 FPS = 30;
		/** Record the main submix (offline mode only: the realtime device's sound can't be lined up with frames). */
		bool bAudio = false;
		/** ffmpeg's output options for the video stream. */
		FString VideoArgs;
		/** Shifts the sound later (positive) or earlier, when muxing. A calibration, normally 0. */
		double AudioOffsetMs = 0.0;
		/** Keep the video-only file, the WAV and ffmpeg's logs beside the take. */
		bool bKeepParts = false;
	};

	/** Starts ffmpeg and the frame grabber. Null, with the reason in OutError, if either can't start. */
	static TUniquePtr<FHVPRecorderTake> Begin(const FSettings& InSettings, TSharedRef<FSceneViewport> Viewport, FString& OutError);
	~FHVPRecorderTake();

	/** Game thread, before the frame is drawn: read this frame back once it's presented. */
	void CaptureFrame();
	/** Game thread, after the frame's audio device update and before its sound is mixed. */
	void BeforeAudio();
	/**
	 * Game thread, once this frame has been drawn and read back, before drawing it again: the drawing read back is
	 * dropped, and the next one is recorded in its place.
	 */
	void RedoFrame();
	/** Game thread: hands frames that have been read back to the encoder, waiting if it's too far behind. */
	void Pump();
	/** Ends the take. True if the file was written. */
	bool Finish();

	/** Seconds into the take of the frame being made now. */
	double GetSeconds() const;
	void AddMarker(double Seconds, const FString& Label);
	const FString& GetFile() const { return Settings.File; }
	int64 GetFramesWritten() const { return FramesWritten; }

private:
	FHVPRecorderTake() = default;
	void Write(const TSharedRef<TArray<FColor>, ESPMode::ThreadSafe>& Pixels);
	bool RunFFmpeg(const FString& Args, const FString& LogName) const;
	bool WriteWav(const FString& Path);

	FSettings Settings;
	FString Base;
	TSharedPtr<FFrameGrabber> Grabber;
	FIntPoint Size = FIntPoint::ZeroValue;

	FProcHandle Encoder;
	void* PipeWrite = nullptr;
	UE::Tasks::FPipe Writer{ TEXT("HVPRecorder.Writer") };
	std::atomic<int32> FramesInFlight{ 0 };
	std::atomic<bool> bWriteFailed{ false };

	/** GFrameCounter of the take's first frame. */
	uint64 FirstFrame = 0;
	int64 NextFrame = 0;
	int64 FramesWritten = 0;
	int64 FramesRepeated = 0;
	/** Drawings of frame RedoIndex to drop as they're read back: those before its last (RedoFrame). */
	int64 RedoIndex = -1;
	int32 RedoDrops = 0;
	int64 FramesRedrawn = 0;
	/** The last frame written, to hold over a gap. */
	TSharedPtr<TArray<FColor>, ESPMode::ThreadSafe> LastPixels;

	bool bAudioStarted = false;
	TArray<FString> Markers;
};
