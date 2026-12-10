#include "Engine/Engine.h"
#include "Engine/World.h"
#include "LetterFontAsset.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "NameEntryActor.h"
#include "TextGrabBridge.h"
#include "TextRenderSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HVPNameEntryTest
{
	/** A font in memory with every key's character, so the test lays out without a project's Default
	    Font: each quad 0.6 x 0.7 em from the baseline up to the cap height. */
	ULetterFontAsset* MakeFont()
	{
		ULetterFontAsset* Font = NewObject<ULetterFontAsset>(GetTransientPackage());
		Font->DisplayName = TEXT("Test");
		Font->CapHeight = 0.7f;
		Font->MSDFMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
		for (const TCHAR* C = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"); *C; ++C)
		{
			FLetterGlyph Glyph;
			Glyph.UVRect = FVector4f(0.f, 0.f, 0.5f, 0.5f);
			Glyph.Quad = FVector4f(0.f, -0.7f, 0.6f, 0.f);
			Glyph.Advance = 0.65f;
			Font->Glyphs.Add(*C, Glyph);
		}
		return Font;
	}

	/** A game world of its own (the text subsystem exists only in game worlds), torn down at scope end. */
	struct FTestWorld
	{
		UWorld* World = nullptr;

		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("HVPNameEntryTest"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
		}

		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};

	void Tick(ANameEntryActor* Entry, float Seconds, float Step = 1.f / 60.f)
	{
		for (float Time = 0.f; Time < Seconds; Time += Step)
		{
			Entry->Tick(Step);
		}
	}

	/** What the bridge reports when a hand picks a letter up and carries it to Where (the bridge poses
	    a held letter). */
	void Grab(ANameEntryActor* Entry, UTextRenderSubsystem* Text, int32 Letter, const FVector& Where)
	{
		FName Group;
		int32 Index;
		Text->GetLetterGroup(Letter, Group, Index);
		Entry->GrabBridge->OnLetterGrabbed.Broadcast(Letter, Group, Index, 0, nullptr, Where);
		Text->SetLetterWorldTransform(Letter, FTransform(Where));
	}

	/** ...carries it on to Where, and lets go there. */
	void Release(ANameEntryActor* Entry, UTextRenderSubsystem* Text, int32 Letter, const FVector& Where)
	{
		Text->SetLetterWorldTransform(Letter, FTransform(Where));
		FName Group;
		int32 Index;
		Text->GetLetterGroup(Letter, Group, Index);
		Entry->GrabBridge->OnLetterReleased.Broadcast(Letter, Group, Index, 0, nullptr, Where);
	}

	FVector Where(UTextRenderSubsystem* Text, int32 Letter)
	{
		return Text->GetLetterWorldTransform(Letter).GetLocation();
	}

	/** Every letter in the bar sits exactly in its space. */
	bool AllInTheirSpaces(ANameEntryActor* Entry, UTextRenderSubsystem* Text)
	{
		const TArray<int32> Slots = Entry->GetBarLetters();
		for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
		{
			if (Slots[Slot] != INDEX_NONE && !Where(Text, Slots[Slot]).Equals(Entry->GetSlotTransform(Slot).GetLocation(), 0.05f))
			{
				return false;
			}
		}
		return true;
	}

	/** Over the bar at Slot (in spaces: 1.5 is between the second and third), Front cm in front of it. */
	FVector OverSlot(ANameEntryActor* Entry, float Slot, float Front = 0.f)
	{
		const int32 Whole = FMath::FloorToInt(Slot);
		const FVector At = FMath::Lerp(Entry->GetSlotTransform(Whole).GetLocation(),
			Entry->GetSlotTransform(Whole + 1).GetLocation(), Slot - Whole);
		return At + Entry->EntryBar->GetForwardVector() * Front;
	}

	/** The bar is centred on its frame: the middle of its first and last spaces is the frame's origin. */
	bool IsBarCentred(ANameEntryActor* Entry)
	{
		const FVector Middle = (Entry->GetSlotTransform(0).GetLocation()
			+ Entry->GetSlotTransform(Entry->GetSlotCount() - 1).GetLocation()) * 0.5f;
		const FTransform Bar = Entry->EntryBar->GetComponentTransform();
		return Middle.Equals(Bar.TransformPosition(FVector(0.3f, 0.f, 0.f)), 0.05f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHVPNameEntryTest, "HVP.NameEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHVPNameEntryTest::RunTest(const FString& Parameters)
{
	using namespace HVPNameEntryTest;
	FTestWorld Test;
	UTextRenderSubsystem* Text = Test.World->GetSubsystem<UTextRenderSubsystem>();
	ANameEntryActor* Entry = Test.World->SpawnActor<ANameEntryActor>();
	if (!TestNotNull(TEXT("Text subsystem"), Text) || !TestNotNull(TEXT("Actor"), Entry))
	{
		return false;
	}
	Entry->Font = MakeFont();  // the host project has no Default Font to fall back on
	Entry->DispatchBeginPlay();  // the test world has no game mode to begin new actors

	const FName Letters(Entry->GetName() + TEXT(".Letters"));
	const FName Phantoms(Entry->GetName() + TEXT(".Phantoms"));
	TestEqual(TEXT("A letter on every key: digits and QWERTY"), Text->GetGroupLetterCount(Letters), 36);
	TestEqual(TEXT("A phantom for every key"), Text->GetGroupLetterCount(Phantoms), 36);
	TestEqual(TEXT("The actor counts its letters"), Entry->GetLetterCount(), 36);
	TestEqual(TEXT("An empty bar has five spaces"), Entry->GetSlotCount(), 5);
	TestTrue(TEXT("Letters are grabbable once shown"), Entry->GrabBridge->GetGrabbables().Num() == 36);

	// Typing through the API: each letter leaves its key for the next space, and the key grows another.
	for (const TCHAR* C : { TEXT("A"), TEXT("L"), TEXT("E"), TEXT("X") })
	{
		TestTrue(FString::Printf(TEXT("Insert %s"), C), Entry->InsertLetter(C));
	}
	TestEqual(TEXT("The bar reads ALEX"), Entry->GetEnteredName(), FString(TEXT("ALEX")));
	TestEqual(TEXT("Three blanks after the last letter"), Entry->GetSlotCount(), 7);
	TestEqual(TEXT("Every key grew its letter back at once"), Entry->GetLetterCount(), 40);
	Tick(Entry, 2.f);
	TestTrue(TEXT("Bar letters settle in their spaces"), AllInTheirSpaces(Entry, Text));
	TestTrue(TEXT("With hands off, the bar is centred"), IsBarCentred(Entry));
	TestFalse(TEXT("A character not on the keyboard"), Entry->InsertLetter(TEXT("#")));

	// Spaces: a letter dropped past the end; inserting into the first word keeps the space before the
	// second; a letter dropped on a space fills it.
	TestTrue(TEXT("S two spaces past X"), Entry->InsertLetter(TEXT("S"), 6));
	TestEqual(TEXT("...is spaced off"), Entry->GetEnteredName(), FString(TEXT("ALEX  S")));
	TestEqual(TEXT("...and the bar grows to keep three blanks after it"), Entry->GetSlotCount(), 10);
	TestTrue(TEXT("Insert Q on L"), Entry->InsertLetter(TEXT("q"), 1));
	TestEqual(TEXT("...moves everything after along, spaces too"), Entry->GetEnteredName(), FString(TEXT("AQLEX  S")));
	TestTrue(TEXT("Remove Q"), Entry->RemoveLetterAt(1));
	TestEqual(TEXT("Its space closes up"), Entry->GetEnteredName(), FString(TEXT("ALEX  S")));
	TestTrue(TEXT("T on the first space"), Entry->InsertLetter(TEXT("T"), 4));
	TestEqual(TEXT("...fills it"), Entry->GetEnteredName(), FString(TEXT("ALEXT S")));
	TestTrue(TEXT("Move S onto the space"), Entry->MoveLetter(6, 5));
	TestEqual(TEXT("...fills it too"), Entry->GetEnteredName(), FString(TEXT("ALEXTS")));
	TestTrue(TEXT("Remove S"), Entry->RemoveLetterAt(5));
	TestTrue(TEXT("Remove T"), Entry->RemoveLetterAt(4));
	TestEqual(TEXT("ALEX again"), Entry->GetEnteredName(), FString(TEXT("ALEX")));
	Tick(Entry, 3.f);
	TestEqual(TEXT("S, Q and T went home and merged"), Entry->GetLetterCount(), 40);
	TestTrue(TEXT("Settled"), AllInTheirSpaces(Entry, Text));
	TestTrue(TEXT("...and centred again"), IsBarCentred(Entry));

	// Pinching B off its key: the key empties, then grows a new B after RespawnSeconds.
	const int32 B = Entry->GetKeyLetter(TEXT("B"));
	TestTrue(TEXT("B has a letter on its key"), B != INDEX_NONE);
	Grab(Entry, Text, B, Where(Text, B) + FVector(5.f, 0.f, 0.f));
	TestEqual(TEXT("B's key is empty while it is held"), Entry->GetKeyLetter(TEXT("B")), int32(INDEX_NONE));
	Tick(Entry, 0.5f);
	TestEqual(TEXT("...and still after half a second"), Entry->GetKeyLetter(TEXT("B")), int32(INDEX_NONE));
	Tick(Entry, 0.6f);
	const int32 NewB = Entry->GetKeyLetter(TEXT("B"));
	TestTrue(TEXT("A new B grew on the key after a second"), NewB != INDEX_NONE && NewB != B);

	// Carried toward the bar: caught from well in front of it, and its space doesn't flicker at a
	// boundary. While it is held, the bar grows to the right without moving any letter.
	const int32 X = Entry->GetBarLetters()[3];
	const FVector XWhere = Where(Text, X);
	Text->SetLetterWorldTransform(B, FTransform(OverSlot(Entry, 4.f, 12.f)));
	Tick(Entry, 1.f / 60.f);
	TestEqual(TEXT("Caught 12 cm in front of the bar, over the space after X"), Entry->GetDropPreviewSlot(), 4);
	Text->SetLetterWorldTransform(B, FTransform(OverSlot(Entry, 4.6f, 12.f)));
	Tick(Entry, 1.f / 60.f);
	TestEqual(TEXT("Just past the middle between two spaces it keeps its space"), Entry->GetDropPreviewSlot(), 4);
	Text->SetLetterWorldTransform(B, FTransform(OverSlot(Entry, 4.8f, 12.f)));
	Tick(Entry, 1.f);
	TestEqual(TEXT("...and moves on further over"), Entry->GetDropPreviewSlot(), 5);
	TestTrue(TEXT("X stayed put while the bar grew under a held letter"), Where(Text, X).Equals(XWhere, 0.01f));

	// Over L, the bar shows L, E and X moved along to make room; let go, B drops in there.
	Text->SetLetterWorldTransform(B, FTransform(OverSlot(Entry, 1.f)));
	Tick(Entry, 1.f);
	const int32 L = Entry->GetBarLetters()[1];
	TestEqual(TEXT("Over L"), Entry->GetDropPreviewSlot(), 1);
	TestTrue(TEXT("L shows one space on"), Where(Text, L).Equals(Entry->GetSlotTransform(2).GetLocation(), 0.05f));
	Release(Entry, Text, B, OverSlot(Entry, 1.f));
	TestEqual(TEXT("B dropped in second"), Entry->GetEnteredName(), FString(TEXT("ABLEX")));
	Tick(Entry, 2.f);
	TestTrue(TEXT("Settled after the drop"), AllInTheirSpaces(Entry, Text));
	TestTrue(TEXT("...and centred once let go"), IsBarCentred(Entry));

	// Carried one space along, a letter swaps with its neighbour: its own space closes as it lands.
	Grab(Entry, Text, B, Where(Text, B));
	TestEqual(TEXT("While B is carried its space stays open"), Entry->GetEnteredName(), FString(TEXT("A LEX")));
	Text->SetLetterWorldTransform(B, FTransform(OverSlot(Entry, 2.f)));
	Tick(Entry, 0.5f);
	TestTrue(TEXT("L shows where B was"), Where(Text, L).Equals(Entry->GetSlotTransform(1).GetLocation(), 0.05f));
	Release(Entry, Text, B, OverSlot(Entry, 2.f));
	TestEqual(TEXT("B and L swapped"), Entry->GetEnteredName(), FString(TEXT("ALBEX")));
	Tick(Entry, 2.f);
	TestTrue(TEXT("Settled after the swap"), AllInTheirSpaces(Entry, Text));

	// Let go just out of the bar's reach, a bar letter goes back to the keyboard, merges there, and its
	// space closes.
	Grab(Entry, Text, B, Where(Text, B));
	Text->SetLetterWorldTransform(B, FTransform(OverSlot(Entry, 2.f, Entry->DropDepthCm + 3.f)));
	Tick(Entry, 1.f / 60.f);
	TestEqual(TEXT("Out of reach: no drop shown"), Entry->GetDropPreviewSlot(), int32(INDEX_NONE));
	Release(Entry, Text, B, OverSlot(Entry, 2.f, Entry->DropDepthCm + 3.f));
	TestEqual(TEXT("B is out of the bar, its space closed"), Entry->GetEnteredName(), FString(TEXT("ALEX")));
	Tick(Entry, 3.f);
	TestFalse(TEXT("...went home and merged into the key's B"), Text->IsValidLetter(B));
	TestEqual(TEXT("No letter was added or lost"), Entry->GetLetterCount(), 40);
	TestTrue(TEXT("The rest settled in their spaces"), AllInTheirSpaces(Entry, Text));

	// A key letter let go in empty space before its key regrows goes back and fills the key itself.
	Entry->RespawnSeconds = 5.f;
	const int32 Z = Entry->GetKeyLetter(TEXT("Z"));
	Grab(Entry, Text, Z, Where(Text, Z) + FVector(10.f, 0.f, 0.f));
	Release(Entry, Text, Z, Where(Text, Z));
	Tick(Entry, 2.f);
	TestEqual(TEXT("Z went home and is its key's letter again"), Entry->GetKeyLetter(TEXT("Z")), Z);
	TestEqual(TEXT("Still no letter added or lost"), Entry->GetLetterCount(), 40);

	// A full bar refuses more: four letters, spaces don't count.
	Entry->MaxLength = 4;
	TestFalse(TEXT("Max length"), Entry->InsertLetter(TEXT("Q")));
	TestEqual(TEXT("ALEX unchanged"), Entry->GetEnteredName(), FString(TEXT("ALEX")));
	Entry->MaxLength = 0;

	// Digits are keys too.
	TestTrue(TEXT("Insert 7 after X"), Entry->InsertLetter(TEXT("7")));
	TestEqual(TEXT("ALEX7"), Entry->GetEnteredName(), FString(TEXT("ALEX7")));
	Tick(Entry, 2.f);
	TestEqual(TEXT("36 keys and 5 in the bar"), Entry->GetLetterCount(), 41);

	// The buttons are pushed by fingertips that come at them from the front.
	auto Push = [&](USceneComponent* Button)
	{
		const FTransform Frame = Button->GetComponentTransform();
		Entry->SetTouchPoints({ Frame.TransformPosition(FVector(4.f, 0.f, 0.f)) });
		Tick(Entry, 1.f / 60.f);
		Entry->SetTouchPoints({ Frame.TransformPosition(FVector(Entry->FingertipRadiusCm - Entry->ButtonPressDepthCm, 0.f, 0.f)) });
		Tick(Entry, 0.1f);
		Entry->SetTouchPoints({});
		Tick(Entry, 0.3f);
	};
	Entry->SetTouchPoints({ Entry->DoneButton->GetComponentTransform().TransformPosition(FVector(-1.5f, 0.f, 0.f)) });
	Tick(Entry, 0.2f);
	Entry->SetTouchPoints({});
	Tick(Entry, 0.2f);
	TestFalse(TEXT("A fingertip arriving from behind DONE doesn't press it"), Entry->IsNameFinished());
	{
		const FTransform Frame = Entry->DoneButton->GetComponentTransform();
		Entry->SetTouchPoints({ Frame.TransformPosition(FVector(Entry->FingertipRadiusCm + 0.5f, 0.f, 0.f)) });
		Tick(Entry, 0.3f);
		Entry->SetTouchPoints({ Frame.TransformPosition(FVector(Entry->FingertipRadiusCm - Entry->ButtonPressDepthCm, 0.f, 0.f)) });
		Tick(Entry, 0.2f);
		Entry->SetTouchPoints({});
		Tick(Entry, 0.3f);
		TestFalse(TEXT("A finger already resting at DONE doesn't press it"), Entry->IsNameFinished());
	}
	const float SpacesWidth = Entry->GetSlotCount() * Entry->CellSizeCm.X;

	// DONE: nothing grabbable, the letters close up into the word, the bar fits it.
	Push(Entry->DoneButton);
	TestTrue(TEXT("DONE finished the name"), Entry->IsNameFinished());
	TestEqual(TEXT("Nothing grabbable once finished"), Entry->GrabBridge->GetGrabbables().Num(), 0);
	const float Midway = Entry->GetBarWidth();
	Tick(Entry, 2.f);
	const float Fitted = Entry->GetBarWidth();
	TestTrue(TEXT("Partway through, the bar is still partway: it keeps pace with its letters"),
		Midway > Fitted + 0.2f * (SpacesWidth - Fitted) && Midway < SpacesWidth - 0.2f * (SpacesWidth - Fitted));
	const TArray<float> Word = Entry->GetWordOffsets();
	const TArray<int32> InBar = Entry->GetBarLetters();
	TestEqual(TEXT("A place in the word per letter"), Word.Num(), 5);
	bool bInOrder = Word.Num() == 5;
	bool bOnWord = Word.Num() == 5 && InBar.Num() == 5;
	for (int32 Index = 0; Index < Word.Num() && bOnWord; ++Index)
	{
		bInOrder &= Index == 0 || Word[Index] > Word[Index - 1];
		bOnWord &= Where(Text, InBar[Index]).Equals(Entry->EntryBar->GetComponentTransform().TransformPosition(FVector(0.3f, -Word[Index], 0.f)), 0.05f);
	}
	TestTrue(TEXT("The word reads left to right"), bInOrder);
	TestTrue(TEXT("Every letter sits in its place in the word"), bOnWord);
	TestTrue(TEXT("Closer together than the spaces"), Word.Num() == 5 && Word.Last() - Word[0] < 4.f * Entry->CellSizeCm.X);
	TestTrue(TEXT("The bar fits the word"), Entry->GetBarWidth() < 5.f * Entry->CellSizeCm.X);
	TestTrue(TEXT("...centred"), Word.Num() == 5 && FMath::Abs(Word[0] + Word.Last()) < Entry->CellSizeCm.X);

	// BACK undoes it all.
	Push(Entry->BackButton);
	TestFalse(TEXT("BACK resumed editing"), Entry->IsNameFinished());
	Tick(Entry, 2.f);
	TestTrue(TEXT("The letters are back in their spaces"), AllInTheirSpaces(Entry, Text));
	TestEqual(TEXT("...and grabbable again"), Entry->GrabBridge->GetGrabbables().Num(), 41);
	TestEqual(TEXT("...the bar its spaces again"), Entry->GetBarWidth(), float(Entry->GetSlotCount() * Entry->CellSizeCm.X), 0.05f);

	// DONE, then OK confirms.
	Push(Entry->DoneButton);
	Tick(Entry, 2.f);
	TestFalse(TEXT("Not confirmed yet"), Entry->IsNameConfirmed());
	Push(Entry->OkButton);
	TestTrue(TEXT("OK confirmed the name"), Entry->IsNameConfirmed());
	TestTrue(TEXT("Resume"), Entry->ResumeEditing());
	Tick(Entry, 2.f);
	TestTrue(TEXT("Remove 7"), Entry->RemoveLetterAt(4));
	Tick(Entry, 3.f);
	TestEqual(TEXT("ALEX again, 7 merged home"), Entry->GetLetterCount(), 40);

	// Leading empty spaces go once hands are off.
	Entry->ClearName();
	TestTrue(TEXT("Cleared"), Entry->GetEnteredName().IsEmpty());
	TestTrue(TEXT("A letter dropped in the fourth space of an empty bar"), Entry->InsertLetter(TEXT("A"), 3));
	TestEqual(TEXT("...is the name"), Entry->GetEnteredName(), FString(TEXT("A")));
	Tick(Entry, 3.f);
	TestEqual(TEXT("...and slides to the start"), Entry->GetBarLetters().Num(), 1);
	TestTrue(TEXT("...settled and centred"), AllInTheirSpaces(Entry, Text) && IsBarCentred(Entry));

	// Clearing sends everything home.
	Entry->ClearName();
	Tick(Entry, 3.f);
	TestEqual(TEXT("Every letter merged back into the keyboard"), Entry->GetLetterCount(), 36);
	TestFalse(TEXT("DONE refuses an empty name"), Entry->FinishName());
	TestEqual(TEXT("Back to five spaces"), Entry->GetSlotCount(), 5);

	// Hidden: nothing grabbable; shown again: every letter is.
	Entry->Hide(true);
	TestTrue(TEXT("Hidden"), Entry->IsFullyHidden());
	TestEqual(TEXT("Nothing grabbable while hidden"), Entry->GrabBridge->GetGrabbables().Num(), 0);
	Entry->Show(true);
	TestEqual(TEXT("Grabbable again once shown"), Entry->GrabBridge->GetGrabbables().Num(), 36);
	return true;
}

#endif
