#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

class FMediaPlayerFacade;
class UMediaPlayer;

/**
 * Offline: keeps Media Framework movies in step with the game's clock, which runs faster or slower than the wall's.
 *
 * The engine moves a silent movie on by the game's own time step. What goes wrong offline is the decoding, which can't
 * keep up with a game running flat out: the movie then stutters or lags. So before each frame this waits until the movie
 * has decoded what that frame may show. The game runs as fast as it can, and the movie at exactly its own speed.
 *
 * That needs a player that decodes ahead and keeps what isn't shown yet: Electra does. WMF presents on the wall's clock
 * and drops what's late. And a movie whose audio track is playing follows its sound. Those, and any movie while it
 * opens, hold the game to real time instead.
 */
class FHVPRecorderMediaClock
{
public:
	/** Once a frame, in the engine tick: the media players move on at the start of the next. */
	void Tick(double FrameSeconds);

private:
	struct FMovie
	{
		bool bDriven = false;
		/** Where the movie was when it was picked up, and the game time since: together, where it should be. */
		FTimespan From = FTimespan::Zero();
		FTimespan Elapsed = FTimespan::Zero();
		/** The furthest it's been from there. */
		FTimespan WorstDrift = FTimespan::Zero();
		FString Name;
		/** Wall seconds spent waiting for it to decode. */
		double Waited = 0.0;
	};

	/** Waits until the movie has the frames for Step more of it decoded. False if they didn't come. */
	static bool WaitForFrames(FMediaPlayerFacade& Facade, FMovie& Movie, FTimespan Step);
	static void Done(const FMovie& Movie);

	void Pace(double FrameSeconds);

	TMap<TWeakObjectPtr<UMediaPlayer>, FMovie> Movies;
	/** Holding to real time: when the next frame is due (wall seconds), else 0. */
	double NextFrameWallSeconds = 0.0;
};
