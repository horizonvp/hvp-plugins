#include "HVPRecorderMediaClock.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HVPRecorderPrivate.h"
#include "IMediaControls.h"
#include "IMediaPlayer.h"
#include "IMediaSamples.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<int32> CVarMediaClock(
	TEXT("hvp.Record.MediaClock"), 2,
	TEXT("Offline, how Media Framework movies are kept in step with the game. 2: movies follow the game's clock where their player allows it, else 1. ")
	TEXT("1: the game is held to real time while a movie plays. 0: neither (movies play at the wrong speed)."));

void FHVPRecorderMediaClock::Tick(double FrameSeconds)
{
	const int32 Mode = CVarMediaClock.GetValueOnGameThread();
	bool bPace = false;
	for (TObjectIterator<UMediaPlayer> It; Mode > 0 && It; ++It)
	{
		UMediaPlayer* MediaPlayer = *It;
		if (MediaPlayer->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			continue;
		}
		const TSharedRef<FMediaPlayerFacade, ESPMode::ThreadSafe> Facade = MediaPlayer->GetPlayerFacade();
		const TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> Player = Facade->GetPlayer();
		FMovie* Movie = Movies.Find(MediaPlayer);
		const float Rate = Facade->GetRate();
		if (!Player || !Facade->IsPlaying() || Facade->IsSeeking() || Rate <= 0.f)
		{
			// Not showing anything new: off our clock, and picked up again from wherever it next plays.
			if (Movie)
			{
				Done(*Movie);
				Movies.Remove(MediaPlayer);
			}
			// Opening takes real time: don't let it cost more frames of the take than it would live.
			bPace |= Player && Facade->IsPreparing();
			continue;
		}

		// A sound component may pick the movie up after it starts, so this can change as it plays.
		const bool bAudio = Facade->GetSelectedTrack(EMediaTrackType::Audio) != INDEX_NONE;
		const FTimespan Step = FTimespan::FromSeconds(FrameSeconds * Rate);
		if (!Movie)
		{
			const bool bDecodesAhead = Player->GetControls().CanControl(EMediaControl::BlockOnFetch);
			Movie = &Movies.Add(MediaPlayer);
			Movie->bDriven = Mode >= 2 && bDecodesAhead && !bAudio;
			Movie->From = Facade->GetTime();
			Movie->Name = FPaths::GetCleanFilename(MediaPlayer->GetUrl());
			UE_LOG(LogHVPRecorder, Log, TEXT("Movie %s (%s): %s"), *Movie->Name, *Facade->GetPlayerName().ToString(),
				Movie->bDriven ? TEXT("on the game's clock")
				: Mode < 2 ? TEXT("game held to real time")
				: bAudio ? TEXT("has sound, game held to real time")
				: TEXT("its player runs on the wall's clock, game held to real time (launch with -EnablePlugins=ElectraPlayer)"));
		}
		else if (Movie->bDriven)
		{
			Movie->Elapsed += Step;
			if (bAudio)
			{
				UE_LOG(LogHVPRecorder, Log, TEXT("Movie %s has sound: game held to real time"), *Movie->Name);
				Movie->bDriven = false;
			}
		}
		if (Movie->bDriven && !WaitForFrames(*Facade, *Movie, Step))
		{
			UE_LOG(LogHVPRecorder, Warning, TEXT("Movie %s stopped decoding at %.2f s: game held to real time for the rest of it"),
				*Movie->Name, Facade->GetTime().GetTotalSeconds());
			Movie->bDriven = false;
		}
		bPace |= !Movie->bDriven;
	}
	for (auto It = Movies.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	if (bPace)
	{
		Pace(FrameSeconds);
	}
	else
	{
		NextFrameWallSeconds = 0.0;
	}
}

bool FHVPRecorderMediaClock::WaitForFrames(FMediaPlayerFacade& Facade, FMovie& Movie, FTimespan Step)
{
	// Not left to the engine's own wait for a frame (SetBlockOnTimeRange): that insists on one particular frame, and hangs
	// for 10 s if the decoder skipped it. The renderer is kept moving meanwhile, as the decoder gets its textures back from it.
	constexpr double GiveUpSeconds = 3.0;
	const TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> Player = Facade.GetPlayer();
	const FTimespan Shown = Facade.GetTime();
	FTimespan Drift = Shown - (Movie.From + Movie.Elapsed);
	Movie.WorstDrift = FMath::Max(Movie.WorstDrift, Drift.GetDuration());

	float MovieFPS = Facade.GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);
	MovieFPS = MovieFPS > 0.f ? MovieFPS : 30.f;
	// What the next step covers, the frame it starts in, and one after that. Fewer as the movie ends.
	const int32 ForStep = FMath::CeilToInt32(Step.GetTotalSeconds() * MovieFPS) + 2;
	const int32 Left = FMath::FloorToInt32((Facade.GetDuration() - Shown).GetTotalSeconds() * MovieFPS) - 2;
	const int32 Needed = FMath::Min3(ForStep, Left, 6);

	const double Start = FPlatformTime::Seconds();
	double Waited = 0.0;
	while (Player->GetSamples().NumVideoSamples() < Needed && Waited < GiveUpSeconds)
	{
		FlushRenderingCommands();
		Player->TickInput(FTimespan::Zero(), FTimespan::MinValue());
		FPlatformProcess::SleepNoStats(0.001f);
		Waited = FPlatformTime::Seconds() - Start;
	}
	Movie.Waited += Waited;
	return Waited < GiveUpSeconds;
}

void FHVPRecorderMediaClock::Done(const FMovie& Movie)
{
	UE_CLOG(Movie.bDriven, LogHVPRecorder, Log, TEXT("Movie %s done after %.2f s: never more than %.3f s from the game's clock; waited %.2f s for it to decode"),
		*Movie.Name, Movie.Elapsed.GetTotalSeconds(), Movie.WorstDrift.GetTotalSeconds(), Movie.Waited);
}

void FHVPRecorderMediaClock::Pace(double FrameSeconds)
{
	// A frame that ran late moves the schedule rather than being made up for: hurrying the game afterwards would only
	// slow the movie down against it.
	const double Now = FPlatformTime::Seconds();
	if (NextFrameWallSeconds > Now)
	{
		FPlatformProcess::SleepNoStats(static_cast<float>(NextFrameWallSeconds - Now));
	}
	NextFrameWallSeconds = FMath::Max(NextFrameWallSeconds, Now) + FrameSeconds;
}
