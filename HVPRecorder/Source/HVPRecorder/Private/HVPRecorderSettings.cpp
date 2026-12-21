#include "HVPRecorderSettings.h"

#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

namespace HVPRecorderSettingsPaths
{
	/** A path as set: relative ones are the project's. */
	FString FromProject(const FString& Path)
	{
		FString Full = Path;
		Full.TrimStartAndEndInline();
		if (Full.IsEmpty())
		{
			return Full;
		}
		if (FPaths::IsRelative(Full))
		{
			Full = FPaths::Combine(FPaths::ProjectDir(), Full);
		}
		Full = FPaths::ConvertRelativePathToFull(Full);
		FPaths::NormalizeDirectoryName(Full);
		return Full;
	}
}

UHVPRecorderSettings::UHVPRecorderSettings()
{
	OutputFolder.Path = TEXT("Saved/HVPRecorder");
}

TArray<FString> UHVPRecorderSettings::GetPlayScripts() const
{
	TArray<FString> Names;
	for (const FString& PlayScript : PlayScripts)
	{
		// It goes on a command line in quotes.
		const FString Name = PlayScript.Replace(TEXT("\""), TEXT("")).TrimStartAndEnd();
		if (!Name.IsEmpty())
		{
			Names.AddUnique(Name);
		}
	}
	return Names;
}

FString UHVPRecorderSettings::GetOutputFolder() const
{
	const FString Folder = HVPRecorderSettingsPaths::FromProject(OutputFolder.Path);
	return Folder.IsEmpty() ? HVPRecorderSettingsPaths::FromProject(TEXT("Saved/HVPRecorder")) : Folder;
}

FString UHVPRecorderSettings::GetFFmpeg() const
{
	return HVPRecorderSettingsPaths::FromProject(FFmpeg.FilePath);
}

FString UHVPRecorderSettings::FindFFmpeg() const
{
	const FString Set = GetFFmpeg();
	if (!Set.IsEmpty())
	{
		return FPaths::FileExists(Set) ? Set : FString();
	}
	return FindOnPath(TEXT("ffmpeg.exe"));
}

FString UHVPRecorderSettings::FindOnPath(const FString& Exe)
{
	TArray<FString> Dirs;
	FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")).ParseIntoArray(Dirs, TEXT(";"), true);
	for (FString& Dir : Dirs)
	{
		Dir.TrimStartAndEndInline();
		Dir.TrimQuotesInline();
		const FString Candidate = FPaths::Combine(Dir, Exe);
		if (!Dir.IsEmpty() && FPaths::FileExists(Candidate))
		{
			return Candidate;
		}
	}
	return FString();
}
