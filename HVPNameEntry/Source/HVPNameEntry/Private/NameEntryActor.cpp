#include "NameEntryActor.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HandGrabSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "LetterFontAsset.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "TextGrabBridge.h"
#include "TextRenderSettings.h"
#include "TextRenderSubsystem.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogNameEntry, Log, All);

namespace
{
	FVector ColorVector(const FLinearColor& Color)
	{
		return FVector(Color.R, Color.G, Color.B);
	}

	/** The first character of In, upper case, if it is a letter or digit; else 0. */
	TCHAR CleanChar(const FString& In)
	{
		const TCHAR C = In.IsEmpty() ? TEXT('\0') : FChar::ToUpper(In[0]);
		return FChar::IsAlnum(C) ? C : TEXT('\0');
	}

	/** Drops the empty spaces after the last letter. */
	void TrimSlots(TArray<int32>& Slots)
	{
		while (Slots.Num() > 0 && Slots.Last() == INDEX_NONE)
		{
			Slots.Pop();
		}
	}

	/** Slots with Letter dropped into space Slot. An empty space (or one past the end) just takes it;
	    on a letter it is inserted, and everything from there on moves along by one, spaces too. */
	TArray<int32> PlaceInto(TArray<int32> Slots, int32 Slot, int32 Letter)
	{
		Slot = FMath::Max(Slot, 0);
		if (Slots.IsValidIndex(Slot) && Slots[Slot] != INDEX_NONE)
		{
			Slots.Insert(Letter, Slot);
		}
		else
		{
			while (Slots.Num() <= Slot)
			{
				Slots.Add(INDEX_NONE);
			}
			Slots[Slot] = Letter;
		}
		TrimSlots(Slots);
		return Slots;
	}

	/** Slots with the empty space Slot closed up (the rest move back by one), if it is still empty. */
	TArray<int32> CloseSpace(TArray<int32> Slots, int32 Slot)
	{
		if (Slots.IsValidIndex(Slot) && Slots[Slot] == INDEX_NONE)
		{
			Slots.RemoveAt(Slot);
		}
		TrimSlots(Slots);
		return Slots;
	}

	/** A line of the outline grids: the engine cube (100 cm a side, centred) squashed to a bar. */
	FTransform LineTransform(const FVector& Centre, float AcrossCm, float UpCm, float ThicknessCm)
	{
		return FTransform(FQuat::Identity, Centre,
			FVector(ThicknessCm / 100.f, FMath::Max(AcrossCm, ThicknessCm) / 100.f, FMath::Max(UpCm, ThicknessCm) / 100.f));
	}
}

ANameEntryActor::ANameEntryActor()
{
	PrimaryActorTick.bCanEverTick = true;

	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));

	auto MakeLines = [this](const TCHAR* Name, USceneComponent* Parent)
	{
		UInstancedStaticMeshComponent* Lines = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
		Lines->SetupAttachment(Parent);
		Lines->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Lines->SetCastShadow(false);
		Lines->NumCustomDataFloats = 3;
		return Lines;
	};
	auto MakeBackground = [this](const TCHAR* Name, USceneComponent* Parent)
	{
		UStaticMeshComponent* Background = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Background->SetupAttachment(Parent);
		Background->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Background->SetCastShadow(false);
		return Background;
	};

	// The keyboard at the origin, tilted back so its letters face up toward the player.
	KeyboardPanel = CreateDefaultSubobject<USceneComponent>(TEXT("KeyboardPanel"));
	KeyboardPanel->SetupAttachment(GetRootComponent());
	KeyboardPanel->SetRelativeRotation(FRotator(35.f, 0.f, 0.f));
	KeyOutlines = MakeLines(TEXT("KeyOutlines"), KeyboardPanel);
	KeyboardBackground = MakeBackground(TEXT("KeyboardBackground"), KeyboardPanel);

	// The bar above it and a little further away, nearly upright.
	EntryBar = CreateDefaultSubobject<USceneComponent>(TEXT("EntryBar"));
	EntryBar->SetupAttachment(GetRootComponent());
	EntryBar->SetRelativeLocationAndRotation(FVector(-8.f, 0.f, 26.f), FRotator(10.f, 0.f, 0.f));
	BarLines = MakeLines(TEXT("BarLines"), EntryBar);
	BarBackground = MakeBackground(TEXT("BarBackground"), EntryBar);

	// The buttons float over the keyboard (LayoutButtons places them); each face is a plane.
	auto MakeButton = [this](const TCHAR* Name, const TCHAR* FaceName, TObjectPtr<UStaticMeshComponent>& OutFace)
	{
		USceneComponent* Frame = CreateDefaultSubobject<USceneComponent>(Name);
		Frame->SetupAttachment(KeyboardPanel);
		UStaticMeshComponent* Face = CreateDefaultSubobject<UStaticMeshComponent>(FaceName);
		Face->SetupAttachment(Frame);
		Face->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Face->SetCastShadow(false);
		// Both the faces and the keyboard's backdrop are translucent, and sorting by distance would flip
		// their order as the head moves (a face popping brighter or dimmer): a face always draws after.
		Face->SetTranslucentSortPriority(1);
		OutFace = Face;
		return Frame;
	};
	DoneButton = MakeButton(TEXT("DoneButton"), TEXT("DoneButtonFace"), DoneButtonFace);
	BackButton = MakeButton(TEXT("BackButton"), TEXT("BackButtonFace"), BackButtonFace);
	OkButton = MakeButton(TEXT("OkButton"), TEXT("OkButtonFace"), OkButtonFace);

	GrabBridge = CreateDefaultSubobject<UTextGrabBridge>(TEXT("GrabBridge"));
	// Small letters close together: take them only with a deliberate, closed pinch, never a loose one
	// or a fist, and only from the pinch, so a resting fingertip can't claim the next key's letter.
	GrabBridge->GrabParams.MaxPinchDistance = 1.5f;
	GrabBridge->GrabParams.bAllowFistGrab = false;
	GrabBridge->GrabParams.bPinchReachOnly = true;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	LineMesh = Cube.Object;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
	KeyboardBackground->SetStaticMesh(Plane.Object);
	BarBackground->SetStaticMesh(Plane.Object);
	DoneButtonFace->SetStaticMesh(Plane.Object);
	BackButtonFace->SetStaticMesh(Plane.Object);
	OkButtonFace->SetStaticMesh(Plane.Object);
	// Without a BackgroundMaterial: the engine's basic shape material, tinted BackgroundColor.
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Basic(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	FallbackBackgroundMaterial = Basic.Object;
}

// --- Layout ----------------------------------------------------------------------------------

void ANameEntryActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	BuildKeys();
	LayoutButtons();
	BuildKeyboardLook();
	UpdateBarWidth(0.f, /*bImmediately=*/true);
	AppliedBackdropReveal = -1.f;
	AppliedGridReveal = -1.f;
	ApplyBackdrops();
	ApplyGrids();
	for (FButton& Button : Buttons)
	{
		Button.Visible = &Button == &Buttons[DoneIndex] ? 1.f : 0.f;
		DrawButton(Button, /*bForce=*/true);
	}
}

void ANameEntryActor::BuildKeys()
{
	Keys.Reset();
	KeyCells.Reset();
	KeyRowOffsets.Reset();
	NumRows = 0;
	float Widest = 0.f;
	for (int32 Row = 0; Row < KeyRows.Num(); ++Row)
	{
		const float Offset = RowOffsets.IsValidIndex(Row) ? RowOffsets[Row] : 0.f;
		int32 Column = 0;
		for (const TCHAR Raw : KeyRows[Row])
		{
			const TCHAR C = FChar::ToUpper(Raw);
			int32 Existing;
			if (!FChar::IsAlnum(C) || Keys.FindChar(C, Existing))
			{
				continue;
			}
			Keys.AppendChar(C);
			KeyCells.Add(FIntPoint(Column++, NumRows));
			KeyRowOffsets.Add(Offset);
		}
		if (Column > 0)
		{
			Widest = FMath::Max(Widest, Column + Offset);
			++NumRows;
		}
	}
	KeyboardWidth = Widest * KeyPitchCm;
}

FVector ANameEntryActor::KeyLocation(int32 Key) const
{
	// Rows run along the panel's -Y (left to right as seen from its +X), the keyboard centred on it.
	const float Across = -KeyboardWidth * 0.5f + (KeyCells[Key].X + KeyRowOffsets[Key] + 0.5f) * KeyPitchCm;
	const float Up = (NumRows - 1) * 0.5f * KeyPitchCm - KeyCells[Key].Y * KeyPitchCm;
	return FVector(0.f, -Across, Up);
}

FTransform ANameEntryActor::KeyTransform(int32 Key) const
{
	// A letter sits a hair in front of its key's outline and phantom.
	return FTransform(KeyLocation(Key) + FVector(0.3f, 0.f, 0.f)) * KeyboardPanel->GetComponentTransform();
}

int32 ANameEntryActor::GetSlotCount() const
{
	return FMath::Max(FMath::Max(InitialSlots, 1), ShownUsed + FMath::Max(TrailingBlanks, 0));
}

float ANameEntryActor::BarLeft() const
{
	return ShownBarLeft;
}

FVector ANameEntryActor::SlotLocation(int32 Slot) const
{
	// The spaces run along the bar's -Y from its left end, which stays put as the bar grows: a space
	// never moves under a hand carrying a letter.
	const float Across = BarLeft() + (Slot + 0.5f) * CellSizeCm.X;
	return FVector(0.3f, -Across, 0.f);
}

FTransform ANameEntryActor::GetSlotTransform(int32 Slot) const
{
	return FTransform(SlotLocation(Slot)) * EntryBar->GetComponentTransform();
}

FTransform ANameEntryActor::BarTarget(int32 Letter) const
{
	return GetSlotTransform(ShownSlot.FindRef(Letter));
}

ANameEntryActor::FPanel ANameEntryActor::KeyboardLook() const
{
	FPanel Panel;
	Panel.Frame = KeyboardPanel;
	Panel.Background = KeyboardBackground;
	Panel.Lines = KeyOutlines;
	// Out to the keys' outer outlines (and DONE, if it reaches past them), and the padding beyond.
	const float Inset = KeyPitchCm - KeySizeCm;
	const float Left = -KeyboardWidth * 0.5f + Inset * 0.5f;
	const float Right = -KeyboardWidth * 0.5f + KeyboardRight;
	Panel.BackingSize = Keys.IsEmpty() ? FVector2D::ZeroVector
		: FVector2D(NumRows * KeyPitchCm - Inset, Right - Left) + FVector2D(2.f * BackgroundPaddingCm);
	Panel.CenterAcross = (Left + Right) * 0.5f;
	Panel.LineFade = KeyboardFade();
	return Panel;
}

ANameEntryActor::FPanel ANameEntryActor::BarLook() const
{
	FPanel Panel;
	Panel.Frame = EntryBar;
	Panel.Background = BarBackground;
	Panel.Lines = BarLines;
	Panel.BackingSize = FVector2D(CellSizeCm.Y, ShownBarWidth) + FVector2D(2.f * BackgroundPaddingCm);
	Panel.CenterAcross = BarLeft() + ShownBarWidth * 0.5f;
	Panel.LineFade = 1.f - WordAlign();
	return Panel;
}

void ANameEntryActor::BuildKeyboardLook()
{
	const FPanel Panel = KeyboardLook();
	for (UInstancedStaticMeshComponent* Lines : { KeyOutlines.Get(), BarLines.Get() })
	{
		Lines->SetStaticMesh(LineMesh);
		UMaterialInterface* Material = GridMaterial;
		if (!Material)
		{
			Material = Cast<UMaterialInterface>(GetDefault<UTextRenderSettings>()->GlyphMeshMaterial.TryLoad());
		}
		Lines->SetMaterial(0, Material);
		Lines->SetNumCustomDataFloats(3);
	}

	// A square outline around each key.
	KeyOutlines->ClearInstances();
	TArray<FTransform> Lines;
	const float Half = KeySizeCm * 0.5f;
	const float T = GridLineThicknessCm;
	for (int32 Key = 0; Key < Keys.Len(); ++Key)
	{
		const FVector Centre = KeyLocation(Key);
		Lines.Add(LineTransform(Centre + FVector(0.f, Half, 0.f), T, KeySizeCm + T, T));
		Lines.Add(LineTransform(Centre + FVector(0.f, -Half, 0.f), T, KeySizeCm + T, T));
		Lines.Add(LineTransform(Centre + FVector(0.f, 0.f, Half), KeySizeCm + T, T, T));
		Lines.Add(LineTransform(Centre + FVector(0.f, 0.f, -Half), KeySizeCm + T, T, T));
	}
	KeyOutlines->AddInstances(Lines, false);
	ApplyLineColors(Panel);

	// The backdrops' materials: one dynamic instance each, made once.
	for (UStaticMeshComponent* Background : { KeyboardBackground.Get(), BarBackground.Get() })
	{
		UMaterialInterface* Parent = BackgroundMaterial ? BackgroundMaterial.Get() : FallbackBackgroundMaterial.Get();
		if (!Parent)
		{
			continue;
		}
		UMaterialInstanceDynamic* Backing = Cast<UMaterialInstanceDynamic>(Background->GetMaterial(0));
		if (!Backing || Backing->Parent != Parent)
		{
			Backing = Background->CreateDynamicMaterialInstance(0, Parent);
		}
		Backing->SetScalarParameterValue(TEXT("CornerRadius"), BackgroundCornerRadiusCm);
		Backing->SetScalarParameterValue(TEXT("BorderWidth"), BackgroundEdgeWidthCm);
		Backing->SetVectorParameterValue(TEXT("FillColor"), BackgroundColor);
		Backing->SetVectorParameterValue(TEXT("EdgeColor"), BackgroundEdgeColor);
		Backing->SetScalarParameterValue(TEXT("FillOpacity"), BackgroundOpacity);
		Backing->SetVectorParameterValue(TEXT("Color"), BackgroundColor);  // the fallback's tint
	}
}

void ANameEntryActor::BuildBarLines()
{
	// The spelling panel's grid: a line between every two spaces, and along the top and bottom, from
	// the bar's fixed left end. While the bar is easing to a new width, its last space is the
	// part-space it has reached. The last instance is the drop marker.
	AppliedBarWidth = ShownBarWidth;
	AppliedBarLeft = ShownBarLeft;
	BarLines->ClearInstances();
	const float Width = ShownBarWidth;
	if (Width <= KINDA_SMALL_NUMBER || CellSizeCm.X <= KINDA_SMALL_NUMBER)
	{
		return;
	}
	const float Left = BarLeft();
	const float T = GridLineThicknessCm;
	TArray<FTransform> Lines;
	const int32 Inner = FMath::CeilToInt(Width / CellSizeCm.X - 0.01f) - 1;
	for (int32 Line = 0; Line <= Inner + 1; ++Line)
	{
		const float Across = Left + (Line <= Inner ? Line * CellSizeCm.X : Width);
		Lines.Add(LineTransform(FVector(0.f, -Across, 0.f), T, CellSizeCm.Y + T, T));
	}
	for (const float Z : { -CellSizeCm.Y * 0.5f, CellSizeCm.Y * 0.5f })
	{
		Lines.Add(LineTransform(FVector(0.f, -(Left + Width * 0.5f), Z), Width + T, T, T));
	}
	Lines.Add(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector));  // the drop marker
	BarLines->AddInstances(Lines, false);
	ApplyLineColors(BarLook());
}

void ANameEntryActor::ApplyBackground(const FPanel& Panel, float Reveal)
{
	// First a vertical line grows to full height, then the backdrop widens out from it. The line is as
	// wide as two edges, so it is all edge: the shader keeps its corners round at any width.
	const float Line = FMath::Max(BackdropLineSeconds, 0.f);
	const float Widen = FMath::Max(BackdropWidenSeconds, 0.f);
	float LineAlpha = Reveal;
	float WidenAlpha = Reveal;
	if (Line + Widen > 0.f)
	{
		const float Time = Reveal * (Line + Widen);
		LineAlpha = Line > 0.f ? FMath::Clamp(Time / Line, 0.f, 1.f) : 1.f;
		WidenAlpha = Widen > 0.f ? FMath::Clamp((Time - Line) / Widen, 0.f, 1.f) : (Time >= Line ? 1.f : 0.f);
	}
	const FVector2D Full = Panel.BackingSize;
	const float LineWidth = FMath::Min(Full.Y, FMath::Max(2.f * BackgroundEdgeWidthCm, 0.2f));
	const FVector2D Size(Full.X * FMath::SmoothStep(0.f, 1.f, LineAlpha),
		FMath::Lerp(LineWidth, Full.Y, FMath::SmoothStep(0.f, 1.f, WidenAlpha)));
	const bool bVisible = Reveal > 0.f && Size.X > KINDA_SMALL_NUMBER && Size.Y > KINDA_SMALL_NUMBER;
	Panel.Background->SetVisibility(bVisible);
	if (!bVisible)
	{
		return;
	}
	// The engine plane (100 cm, normal +Z) pitched to face +X: its X axis runs up the panel, its Y across.
	Panel.Background->SetRelativeTransform(FTransform(FRotator(-90.f, 0.f, 0.f), FVector(-0.5f, -Panel.CenterAcross, 0.f),
		FVector(Size.X / 100.f, Size.Y / 100.f, 1.f)));
	if (UMaterialInstanceDynamic* Backing = Cast<UMaterialInstanceDynamic>(Panel.Background->GetMaterial(0)))
	{
		Backing->SetVectorParameterValue(TEXT("Size"), FLinearColor(Size.X, Size.Y, 0.f));
	}
}

void ANameEntryActor::ApplyLineColors(const FPanel& Panel)
{
	// The lines are opaque: they fade from the backdrop's fill colour to their own, over the backdrop.
	const float Fade = FMath::SmoothStep(0.f, 1.f, GridReveal) * Panel.LineFade;
	const FLinearColor Color = FMath::Lerp(BackgroundColor, GridColor, Fade);
	Panel.Lines->SetVisibility(Fade > 0.f);
	const int32 Count = Panel.Lines->GetInstanceCount();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Panel.Lines->SetCustomData(Index, { Color.R, Color.G, Color.B }, Index == Count - 1);
	}
	if (Panel.Lines == BarLines)
	{
		UpdateDropMarker();
	}
}

void ANameEntryActor::UpdateDropMarker()
{
	// A short bar along the bottom of the space a carried letter would drop into, in the hover colour.
	const int32 Count = BarLines->GetInstanceCount();
	if (Count == 0)
	{
		return;
	}
	const bool bShown = HoverSlot != INDEX_NONE && GridReveal > 0.f;
	const float T = GridLineThicknessCm;
	const FVector Centre = SlotLocation(FMath::Max(HoverSlot, 0)) * FVector(0.f, 1.f, 1.f)
		+ FVector(0.1f, 0.f, -CellSizeCm.Y * 0.5f + 3.f * T);
	BarLines->UpdateInstanceTransform(Count - 1, bShown ? LineTransform(Centre, CellSizeCm.X * 0.6f, 2.f * T, T)
		: FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), false, false, true);
	BarLines->SetCustomData(Count - 1, { HoverColor.R, HoverColor.G, HoverColor.B }, true);
}

// --- Appearance ------------------------------------------------------------------------------

void ANameEntryActor::Show(bool bImmediately)
{
	if (IsFullyShown())
	{
		return;
	}
	bWantShown = true;
	bRevealSettled = false;
	if (bImmediately)
	{
		LetterReveal = BackdropReveal = GridReveal = 1.f;
	}
	UpdateReveal(0.f);
}

void ANameEntryActor::Hide(bool bImmediately)
{
	if (IsFullyHidden())
	{
		return;
	}
	bWantShown = false;
	bRevealSettled = false;
	WithdrawLetters();
	if (bImmediately)
	{
		LetterReveal = BackdropReveal = GridReveal = 0.f;
	}
	UpdateReveal(0.f);
}

void ANameEntryActor::WithdrawLetters()
{
	if (!bGrabbablesLive)
	{
		return;
	}
	bGrabbablesLive = false;
	// Clearing the bridge empties the hands without a release, so held letters are sent home here.
	GrabBridge->ClearGrabbables();
	for (TPair<int32, FTile>& Pair : Tiles)
	{
		FTile& Tile = Pair.Value;
		Tile.bHovered = false;
		if (Tile.State == ETileState::Held)
		{
			CloseOrigin(Tile);
			SendHome(Tile);
		}
		SetLetterColor(Tile);
	}
	if (HoverSlot != INDEX_NONE)
	{
		HoverSlot = HoverLetter = INDEX_NONE;
		UpdateLayout();
	}
}

void ANameEntryActor::UpdateReveal(float DeltaSeconds)
{
	// Each stage moves only once the one before it has finished. Showing: letters, backdrops, outlines.
	// Hiding: letters, outlines, backdrops. A Hide during a Show (or the other way) carries on from
	// wherever each stage had got to.
	auto Advance = [DeltaSeconds](float& Value, float Seconds, float Target)
	{
		const float Step = Seconds > 0.f ? DeltaSeconds / Seconds : 1.f;
		Value = Target > Value ? FMath::Min(Value + Step, Target) : FMath::Max(Value - Step, Target);
		return Value == Target;
	};
	const float Target = bWantShown ? 1.f : 0.f;
	const float BackdropSeconds = FMath::Max(BackdropLineSeconds, 0.f) + FMath::Max(BackdropWidenSeconds, 0.f);
	if (bWantShown)
	{
		if (Advance(LetterReveal, LetterScaleSeconds, Target) && Advance(BackdropReveal, BackdropSeconds, Target))
		{
			Advance(GridReveal, GridFadeSeconds, Target);
		}
	}
	else if (Advance(LetterReveal, LetterScaleSeconds, Target) && Advance(GridReveal, GridFadeSeconds, Target))
	{
		Advance(BackdropReveal, BackdropSeconds, Target);
	}

	if (BackdropReveal != AppliedBackdropReveal)
	{
		ApplyBackdrops();
	}
	if (GridReveal != AppliedGridReveal)
	{
		ApplyGrids();
	}
	if (!bRevealSettled && LetterReveal == Target && BackdropReveal == Target && GridReveal == Target)
	{
		bRevealSettled = true;
		if (bWantShown)
		{
			if (!bFinished && FinishAlpha <= 0.f)
			{
				bGrabbablesLive = true;
				SubmitGrabbables();
			}
			OnShown.Broadcast();
		}
		else
		{
			OnHidden.Broadcast();
		}
	}
}

float ANameEntryActor::LetterScale() const
{
	return FMath::SmoothStep(0.f, 1.f, LetterReveal);
}

FTransform ANameEntryActor::Revealed(FTransform Transform, float Scale) const
{
	Transform.SetScale3D(Transform.GetScale3D() * (LetterScale() * Scale));
	return Transform;
}

void ANameEntryActor::ApplyBackdrops()
{
	AppliedBackdropReveal = BackdropReveal;
	ApplyBackground(KeyboardLook(), BackdropReveal);
	ApplyBackground(BarLook(), BackdropReveal);
}

void ANameEntryActor::ApplyGrids()
{
	AppliedGridReveal = GridReveal;
	AppliedFinishAlpha = FinishAlpha;
	ApplyLineColors(KeyboardLook());
	ApplyLineColors(BarLook());
	ApplyPhantoms();
}

void ANameEntryActor::ApplyPhantoms()
{
	// The phantoms come and go with the outlines, scaling.
	UTextRenderSubsystem* Text = GetText();
	if (!Text || Text->GetGroupLetterCount(PhantomGroup) != Keys.Len())
	{
		return;
	}
	const float Alpha = FMath::SmoothStep(0.f, 1.f, GridReveal) * KeyboardFade();
	const FTransform Frame = KeyboardPanel->GetComponentTransform();
	for (int32 Key = 0; Key < Keys.Len(); ++Key)
	{
		Text->SetGroupLetterWorldTransform(PhantomGroup, Key, FTransform(FQuat::Identity, KeyLocation(Key), FVector(Alpha)) * Frame);
	}
}

void ANameEntryActor::UpdatePhantom(int32 Key)
{
	// An empty key, or one whose new letter is still growing in, shows its phantom.
	const FTile* Tile = KeyTile.IsValidIndex(Key) ? Tiles.Find(KeyTile[Key]) : nullptr;
	const bool bShown = !Tile || Tile->Appear < 1.f;
	if (PhantomShown.IsValidIndex(Key) && PhantomShown[Key] != bShown)
	{
		PhantomShown[Key] = bShown;
		if (UTextRenderSubsystem* Text = GetText())
		{
			Text->SetGroupLetterVisible(PhantomGroup, Key, bShown);
		}
	}
}

// --- Play ------------------------------------------------------------------------------------

void ANameEntryActor::BeginPlay()
{
	Super::BeginPlay();
	TileGroup = FName(GetName() + TEXT(".Letters"));
	PhantomGroup = FName(GetName() + TEXT(".Phantoms"));
	ButtonGroup = FName(GetName() + TEXT(".Buttons"));
	LayoutGroup = FName(GetName() + TEXT(".Layout"));
	GrabBridge->OnLetterGrabbed.AddUniqueDynamic(this, &ANameEntryActor::HandleLetterGrabbed);
	GrabBridge->OnLetterReleased.AddUniqueDynamic(this, &ANameEntryActor::HandleLetterReleased);
	GrabBridge->OnLetterHoverBegin.AddUniqueDynamic(this, &ANameEntryActor::HandleLetterHoverBegin);
	GrabBridge->OnLetterHoverEnd.AddUniqueDynamic(this, &ANameEntryActor::HandleLetterHoverEnd);
	LetterReveal = BackdropReveal = GridReveal = bStartShown ? 1.f : 0.f;
	bWantShown = bStartShown;
	bRevealSettled = true;
	bGrabbablesLive = bStartShown;
	BuildKeys();
	LayoutButtons();
	BuildKeyboardLook();
	BuildLetters();
	UpdateBarWidth(0.f, /*bImmediately=*/true);
	AppliedBackdropReveal = -1.f;
	AppliedGridReveal = -1.f;
	ApplyBackdrops();
	ApplyGrids();
}

void ANameEntryActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RemoveLetters();
	Super::EndPlay(EndPlayReason);
}

UTextRenderSubsystem* ANameEntryActor::GetText() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UTextRenderSubsystem>() : nullptr;
}

void ANameEntryActor::RemoveLetters()
{
	if (GrabBridge)
	{
		GrabBridge->ClearGrabbables();
	}
	if (UTextRenderSubsystem* Text = GetText())
	{
		Text->RemoveGroup(TileGroup);
		Text->RemoveGroup(PhantomGroup);
		Text->RemoveGroup(ButtonGroup);
		Text->RemoveGroup(LayoutGroup);
	}
	Tiles.Reset();
	Slots.Reset();
	HoverSlot = HoverLetter = INDEX_NONE;
	ShownSlot.Reset();
	ShownUsed = 0;
	bAnyHeld = false;
	KeyTile.Init(INDEX_NONE, Keys.Len());
	KeyRespawn.Init(-1.f, Keys.Len());
	PhantomShown.Init(true, Keys.Len());
}

void ANameEntryActor::BuildLetters()
{
	RemoveLetters();
	UTextRenderSubsystem* Text = GetText();
	if (!Text || Keys.IsEmpty())
	{
		return;
	}

	// The phantoms: a letter on every key, relative to the keyboard, which is their group's frame.
	// Each shows only while its key is empty.
	FTextGroupStyle Phantoms;
	Phantoms.Font = Font;
	Phantoms.Technique = PhantomTechnique;
	Phantoms.CapHeightCm = LetterCapHeightCm;
	Text->SetGroupStyle(PhantomGroup, Phantoms);
	Text->SetGroupFrame(PhantomGroup, KeyboardPanel);
	TArray<FTextLetter> Ghosts;
	for (int32 Key = 0; Key < Keys.Len(); ++Key)
	{
		FTextLetter& Letter = Ghosts.AddDefaulted_GetRef();
		Letter.Character = FString(1, &Keys[Key]);
		Letter.Transform = FTransform(KeyLocation(Key));
		Letter.CustomData = { PhantomColor.R, PhantomColor.G, PhantomColor.B };
	}
	Text->SetGroupLetters(PhantomGroup, Ghosts);

	// The letters themselves, in world space: they leave the keyboard for hands and the bar.
	FTextGroupStyle Letters;
	Letters.Font = Font;
	Letters.Technique = LetterTechnique;
	Letters.CapHeightCm = LetterCapHeightCm;
	Text->SetGroupStyle(TileGroup, Letters);
	const bool bLive = bGrabbablesLive;
	bGrabbablesLive = false;  // submitted once, below, rather than per key
	for (int32 Key = 0; Key < Keys.Len(); ++Key)
	{
		SpawnKeyLetter(Key, /*bAtOnce=*/true);
	}
	bGrabbablesLive = bLive;
	if (bGrabbablesLive)
	{
		SubmitGrabbables();
	}
	LastLetterScale = -1.f;  // pose every letter on the next tick
	BuildButtonLabels();
}

ANameEntryActor::FTile* ANameEntryActor::SpawnKeyLetter(int32 Key, bool bAtOnce)
{
	UTextRenderSubsystem* Text = GetText();
	if (!Text || !KeyTile.IsValidIndex(Key))
	{
		return nullptr;
	}
	FTextLetter New;
	New.Character = FString(1, &Keys[Key]);
	New.Transform = Revealed(KeyTransform(Key), bAtOnce ? 1.f : 0.f);
	New.CustomData = { KeyColor.R, KeyColor.G, KeyColor.B };
	const int32 Letter = Text->GetGroupLetterIndex(TileGroup, Text->AddGroupLetter(TileGroup, New));

	FTile& Tile = Tiles.Add(Letter);
	Tile.Letter = Letter;
	Tile.Char = Keys[Key];
	Tile.Key = Key;
	Tile.State = ETileState::OnKey;
	Tile.Appear = bAtOnce ? 1.f : 0.f;
	Tile.bPosed = bAtOnce;
	KeyTile[Key] = Letter;
	KeyRespawn[Key] = -1.f;
	UpdatePhantom(Key);
	if (bGrabbablesLive)
	{
		SubmitGrabbables();
	}
	return Tiles.Find(Letter);
}

void ANameEntryActor::SubmitGrabbables()
{
	// Every letter is grabbable: on a key, in the bar, or on its way somewhere.
	GrabBridge->SubmitGroup(TileGroup);
}

void ANameEntryActor::SetLetterColor(const FTile& Tile)
{
	if (UTextRenderSubsystem* Text = GetText())
	{
		const FLinearColor& Color = Tile.bHovered ? HoverColor : Tile.State == ETileState::InBar ? PlacedColor : KeyColor;
		Text->SetLetterCustomDataVector(Tile.Letter, 0, ColorVector(Color));
	}
}

// --- The name --------------------------------------------------------------------------------

FString ANameEntryActor::GetEnteredName() const
{
	// Slots ends on a letter; an empty space before one is a space, and leading ones are trimmed.
	FString Name;
	for (const int32 Letter : Slots)
	{
		const FTile* Tile = Tiles.Find(Letter);
		Name.AppendChar(Tile ? Tile->Char : TEXT(' '));
	}
	Name.TrimStartInline();
	return Name;
}

void ANameEntryActor::NotifyNameChanged()
{
	if (bFinished)
	{
		SetWord();  // changed from code while finished: the word follows
	}
	OnNameChanged.Broadcast(GetEnteredName());
}

void ANameEntryActor::TakeOffKey(FTile& Tile)
{
	if (KeyTile.IsValidIndex(Tile.Key) && KeyTile[Tile.Key] == Tile.Letter)
	{
		KeyTile[Tile.Key] = INDEX_NONE;
		KeyRespawn[Tile.Key] = FMath::Max(RespawnSeconds, 0.f);
		UpdatePhantom(Tile.Key);
	}
	Tile.Appear = 1.f;  // a letter pulled while still growing in is full size in the hand
}

void ANameEntryActor::TakeOutOfBar(FTile& Tile, bool bKeepSpace)
{
	const int32 Slot = Slots.Find(Tile.Letter);
	if (Slot == INDEX_NONE)
	{
		return;
	}
	// A letter picked up keeps its space open until it is dropped (then the space closes, as text
	// does when a letter is moved), so nothing shifts under the hand meanwhile.
	Slots[Slot] = INDEX_NONE;
	if (bKeepSpace)
	{
		Tile.BarOrigin = Slot;
		TrimSlots(Slots);
	}
	else
	{
		Slots = CloseSpace(MoveTemp(Slots), Slot);
	}
	UpdateLayout();
	NotifyNameChanged();
}

void ANameEntryActor::CloseOrigin(FTile& Tile)
{
	if (Tile.BarOrigin == INDEX_NONE)
	{
		return;
	}
	Slots = CloseSpace(MoveTemp(Slots), Tile.BarOrigin);
	Tile.BarOrigin = INDEX_NONE;
	UpdateLayout();
	NotifyNameChanged();
}

void ANameEntryActor::PutInBar(FTile& Tile, int32 Slot)
{
	// The bar was showing this letter's drop already: the others are where they end up.
	HoverSlot = HoverLetter = INDEX_NONE;
	Slots = PlaceInto(CloseSpace(MoveTemp(Slots), Tile.BarOrigin), Slot, Tile.Letter);
	Tile.BarOrigin = INDEX_NONE;
	Tile.State = ETileState::InBar;
	SetLetterColor(Tile);
	UpdateLayout();
	const int32 Key = Tile.Key;
	NotifyNameChanged();
	// Dropping the letter grows its key's next one at once. Last: spawning can move Tile in memory.
	if (KeyTile.IsValidIndex(Key) && KeyTile[Key] == INDEX_NONE)
	{
		SpawnKeyLetter(Key, /*bAtOnce=*/false);
	}
}

void ANameEntryActor::SendHome(FTile& Tile)
{
	Tile.State = ETileState::Returning;
	SetLetterColor(Tile);
	SetEaseFrom(Tile, KeyTransform(Tile.Key));
}

void ANameEntryActor::SetEaseFrom(FTile& Tile, const FTransform& Target)
{
	// Where it is, as an offset from where it is going, for Tick to ease away.
	const FTransform Current = GetText()->GetLetterWorldTransform(Tile.Letter);
	Tile.Offset = Current.GetLocation() - Target.GetLocation();
	Tile.RotationOffset = Target.GetRotation().Inverse() * Current.GetRotation();
}

void ANameEntryActor::UpdateLayout()
{
	// The bar as it is, or as it would be with the carried letter dropped where it is over (its own
	// space, if it came from the bar, closed up).
	const FTile* Carried = Tiles.Find(HoverLetter);
	const TArray<int32> Shown = HoverSlot != INDEX_NONE
		? PlaceInto(CloseSpace(Slots, Carried ? Carried->BarOrigin : INDEX_NONE), HoverSlot, HoverLetter) : Slots;
	ShownUsed = Shown.Num();
	const TMap<int32, int32> Was = MoveTemp(ShownSlot);
	ShownSlot.Reset();
	for (int32 Slot = 0; Slot < Shown.Num(); ++Slot)
	{
		if (Shown[Slot] != INDEX_NONE && Shown[Slot] != HoverLetter)
		{
			ShownSlot.Add(Shown[Slot], Slot);
		}
	}
	// Only letters whose space changed start a new ease: the rest carry on undisturbed.
	for (const TPair<int32, int32>& Pair : ShownSlot)
	{
		const int32* Before = Was.Find(Pair.Key);
		FTile* Tile = Tiles.Find(Pair.Key);
		if (Tile && Tile->State == ETileState::InBar && (!Before || *Before != Pair.Value))
		{
			SetEaseFrom(*Tile, BarTarget(Pair.Key));
		}
	}
	UpdateDropMarker();
}

int32 ANameEntryActor::GetLetterCountInBar() const
{
	int32 Count = 0;
	for (const int32 Letter : Slots)
	{
		Count += Letter != INDEX_NONE;
	}
	return Count;
}

bool ANameEntryActor::InsertLetter(const FString& Character, int32 Slot)
{
	const TCHAR C = CleanChar(Character);
	int32 Key = INDEX_NONE;
	if (!C || !Keys.FindChar(C, Key) || !GetText())
	{
		return false;
	}
	if (MaxLength > 0 && GetLetterCountInBar() >= MaxLength)
	{
		return false;
	}
	// The key's letter if it has one, else a new one there.
	FTile* Tile = Tiles.Find(KeyTile[Key]);
	if (!Tile)
	{
		Tile = SpawnKeyLetter(Key, /*bAtOnce=*/true);
	}
	if (!Tile)
	{
		return false;
	}
	TakeOffKey(*Tile);
	PutInBar(*Tile, Slot < 0 ? Slots.Num() : Slot);
	return true;
}

bool ANameEntryActor::RemoveLetterAt(int32 Slot)
{
	if (!Slots.IsValidIndex(Slot))
	{
		return false;
	}
	FTile* Tile = Tiles.Find(Slots[Slot]);
	if (!Tile)
	{
		return false;
	}
	TakeOutOfBar(*Tile, /*bKeepSpace=*/false);
	SendHome(*Tile);
	return true;
}

bool ANameEntryActor::MoveLetter(int32 From, int32 To)
{
	if (!Slots.IsValidIndex(From) || Slots[From] == INDEX_NONE)
	{
		return false;
	}
	const int32 Letter = Slots[From];
	Slots.RemoveAt(From);
	Slots = PlaceInto(MoveTemp(Slots), To, Letter);
	UpdateLayout();
	NotifyNameChanged();
	return true;
}

void ANameEntryActor::ClearName()
{
	if (Slots.IsEmpty())
	{
		return;
	}
	const TArray<int32> Letters = MoveTemp(Slots);
	Slots.Reset();
	UpdateLayout();
	for (const int32 Letter : Letters)
	{
		if (FTile* Tile = Tiles.Find(Letter))
		{
			SendHome(*Tile);
		}
	}
	NotifyNameChanged();
}

void ANameEntryActor::DebugTypeName()
{
	if (!GetWorld() || !GetWorld()->IsGameWorld() || !GetText())
	{
		UE_LOG(LogNameEntry, Warning, TEXT("%s: Debug Type Name works while playing: select this actor in the play world's outliner"), *GetName());
		return;
	}
	ClearName();
	for (const TCHAR C : DebugName)
	{
		if (FChar::IsAlpha(C) && !InsertLetter(FString(1, &C)))
		{
			UE_LOG(LogNameEntry, Warning, TEXT("%s: Debug Type Name: '%c' is not on the keyboard, or the bar is full"), *GetName(), C);
		}
	}
}

void ANameEntryActor::DebugClearName()
{
	if (!GetWorld() || !GetWorld()->IsGameWorld())
	{
		UE_LOG(LogNameEntry, Warning, TEXT("%s: Debug Clear Name works while playing"), *GetName());
		return;
	}
	ClearName();
}

void ANameEntryActor::DebugPressDone()
{
	PressButton(DoneIndex);
}

void ANameEntryActor::DebugPressBack()
{
	PressButton(BackIndex);
}

void ANameEntryActor::DebugPressOk()
{
	PressButton(OkIndex);
}

int32 ANameEntryActor::GetKeyLetter(const FString& Character) const
{
	const TCHAR C = CleanChar(Character);
	int32 Key = INDEX_NONE;
	return C && Keys.FindChar(C, Key) && KeyTile.IsValidIndex(Key) ? KeyTile[Key] : INDEX_NONE;
}

// --- Tick ------------------------------------------------------------------------------------

void ANameEntryActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateReveal(DeltaSeconds);
	if (!GetText() || Keys.IsEmpty())
	{
		return;
	}
	UpdateFinish(DeltaSeconds);
	UpdateRespawns(DeltaSeconds);
	UpdateHeldLetters();
	UpdateBarWidth(DeltaSeconds, /*bImmediately=*/false);
	UpdateButtons(DeltaSeconds);
	if (LetterReveal <= 0.f && bLettersDrawnHidden)
	{
		return;  // nothing of the letters is drawn, and they are already at nothing
	}
	bLettersDrawnHidden = LetterReveal <= 0.f;
	UpdateTiles(DeltaSeconds);
}

void ANameEntryActor::UpdateRespawns(float DeltaSeconds)
{
	for (int32 Key = 0; Key < KeyRespawn.Num(); ++Key)
	{
		if (KeyRespawn[Key] < 0.f)
		{
			continue;
		}
		KeyRespawn[Key] -= DeltaSeconds;
		if (KeyRespawn[Key] <= 0.f)
		{
			KeyRespawn[Key] = -1.f;
			if (KeyTile[Key] == INDEX_NONE)
			{
				SpawnKeyLetter(Key, /*bAtOnce=*/false);
			}
		}
	}
}

void ANameEntryActor::UpdateBarWidth(float DeltaSeconds, bool bImmediately)
{
	// Finishing (and back), the bar keeps pace with its letters: its width and centring follow the same
	// progress, from its spaces to the word with half a space to spare at each end.
	if (FinishAlpha > 0.f)
	{
		const float Align = WordAlign();
		ShownBarWidth = FMath::Lerp(GetSlotCount() * CellSizeCm.X, WordWidth + CellSizeCm.X, Align);
		ShownBarLeft = -ShownBarWidth * 0.5f;
		if (ShownBarWidth != AppliedBarWidth || ShownBarLeft != AppliedBarLeft)
		{
			BuildBarLines();
			ApplyBackground(BarLook(), BackdropReveal);
		}
		return;
	}
	const float Target = GetSlotCount() * CellSizeCm.X;
	ShownBarWidth = bImmediately || FMath::IsNearlyEqual(ShownBarWidth, Target, 0.01f)
		? Target : FMath::FInterpTo(ShownBarWidth, Target, DeltaSeconds, ResizeSpeed);
	// While a hand holds a letter the bar's left end stays put, so no space moves under the hand: it
	// only grows to the right. With hands off, leading empty spaces go (the letters stay where they
	// are) and the bar eases back to the middle of its frame.
	float TargetLeft = ShownBarLeft;
	if (!bAnyHeld && HoverSlot == INDEX_NONE)
	{
		int32 Leading = 0;
		while (Leading < Slots.Num() && Slots[Leading] == INDEX_NONE)
		{
			++Leading;
		}
		if (Leading > 0)
		{
			Slots.RemoveAt(0, Leading);
			ShownBarLeft += Leading * CellSizeCm.X;
			UpdateLayout();
		}
		TargetLeft = -Target * 0.5f;
	}
	ShownBarLeft = bImmediately || FMath::IsNearlyEqual(ShownBarLeft, TargetLeft, 0.01f)
		? TargetLeft : FMath::FInterpTo(ShownBarLeft, TargetLeft, DeltaSeconds, ResizeSpeed);
	if (ShownBarWidth != AppliedBarWidth || ShownBarLeft != AppliedBarLeft)
	{
		BuildBarLines();
		ApplyBackground(BarLook(), BackdropReveal);
	}
}

int32 ANameEntryActor::FindDropSlot(const FVector& World, int32 Current) const
{
	if (MaxLength > 0 && GetLetterCountInBar() >= MaxLength)
	{
		return INDEX_NONE;
	}
	// In the bar's frame: near its plane, and over it or just beyond its ends and edges. Once over it,
	// the zone grows by DropZoneHold, so a hand's wobble at its edge doesn't flicker the drop in and out.
	const FVector Local = EntryBar->GetComponentTransform().InverseTransformPosition(World);
	const float Hold = Current != INDEX_NONE ? FMath::Max(DropZoneHold, 1.f) : 1.f;
	const float Margin = DropMarginCm * Hold;
	const float Across = -Local.Y - BarLeft();  // from the bar's left end
	if (FMath::Abs(Local.X) > DropDepthCm * Hold || FMath::Abs(Local.Z) > CellSizeCm.Y * 0.5f + Margin
		|| Across < -Margin || Across > ShownBarWidth + Margin)
	{
		return INDEX_NONE;
	}
	// The nearest space, in spaces from the first one's middle. The space it was over keeps it until it
	// is SlotHysteresis past the middle between the two.
	const float Position = Across / CellSizeCm.X - 0.5f;
	const int32 Last = FMath::Max(GetSlotCount() - 1, 0);
	if (Current != INDEX_NONE && FMath::Abs(Position - Current) < 0.5f + SlotHysteresis)
	{
		return FMath::Clamp(Current, 0, Last);
	}
	return FMath::Clamp(FMath::RoundToInt(Position), 0, Last);
}

void ANameEntryActor::UpdateHeldLetters()
{
	// The held letter over the bar (the one already showing its drop first) shows where it would go.
	UTextRenderSubsystem* Text = GetText();
	bAnyHeld = false;
	for (const TPair<int32, FTile>& Pair : Tiles)
	{
		bAnyHeld |= Pair.Value.State == ETileState::Held;
	}
	int32 Slot = INDEX_NONE;
	int32 Letter = INDEX_NONE;
	if (const FTile* Hovering = Tiles.Find(HoverLetter); Hovering && Hovering->State == ETileState::Held)
	{
		Slot = FindDropSlot(Text->GetLetterWorldTransform(HoverLetter).GetLocation(), HoverSlot);
		Letter = Slot != INDEX_NONE ? HoverLetter : INDEX_NONE;
	}
	if (Slot == INDEX_NONE)
	{
		for (const TPair<int32, FTile>& Pair : Tiles)
		{
			if (Pair.Value.State == ETileState::Held && Pair.Key != HoverLetter)
			{
				Slot = FindDropSlot(Text->GetLetterWorldTransform(Pair.Key).GetLocation(), INDEX_NONE);
				if (Slot != INDEX_NONE)
				{
					Letter = Pair.Key;
					break;
				}
			}
		}
	}
	if (Slot != HoverSlot || Letter != HoverLetter)
	{
		HoverSlot = Slot;
		HoverLetter = Letter;
		UpdateLayout();
	}
}

void ANameEntryActor::UpdateTiles(float DeltaSeconds)
{
	UTextRenderSubsystem* Text = GetText();
	// Letters sitting on their keys are posed again only when the keyboard moves or the reveal scales
	// them: most frames, only the few letters on the move are touched.
	const FTransform KeyFrame = KeyboardPanel->GetComponentTransform();
	const float Scale = LetterScale();
	const float Fade = KeyboardFade();  // the keyboard's letters go as the name is finished
	const bool bKeysMoved = Scale != LastLetterScale || Fade != LastKeyboardFade || !KeyFrame.Equals(LastKeyboardFrame, 0.001f);
	LastKeyboardFrame = KeyFrame;
	LastLetterScale = Scale;
	LastKeyboardFade = Fade;
	const float Align = WordAlign();
	const FTransform BarFrame = EntryBar->GetComponentTransform();

	TArray<int32> Merged;
	for (TPair<int32, FTile>& Pair : Tiles)
	{
		FTile& Tile = Pair.Value;
		switch (Tile.State)
		{
		case ETileState::OnKey:
			if (Tile.Appear < 1.f)
			{
				Tile.Appear = RespawnGrowSeconds > 0.f ? FMath::Min(Tile.Appear + DeltaSeconds / RespawnGrowSeconds, 1.f) : 1.f;
				Tile.bPosed = false;
				if (Tile.Appear >= 1.f)
				{
					UpdatePhantom(Tile.Key);
				}
			}
			if (!Tile.bPosed || bKeysMoved)
			{
				Text->SetLetterWorldTransform(Tile.Letter, Revealed(KeyTransform(Tile.Key), FMath::SmoothStep(0.f, 1.f, Tile.Appear) * Fade));
				Tile.bPosed = true;
			}
			break;
		case ETileState::Returning:
		case ETileState::InBar:
		{
			// The offset from the target eases to nothing, VInterpTo-style, while the target itself may
			// move (the bar widens, a panel is moved): this ends exactly on it, with no jump.
			const bool bInBar = Tile.State == ETileState::InBar;
			FTransform Target = bInBar ? BarTarget(Tile.Letter) : KeyTransform(Tile.Key);
			if (bInBar && Align > 0.f)
			{
				// Toward its place in the finished word.
				const FVector Word = BarFrame.TransformPosition(FVector(0.3f, -WordAcross.FindRef(Tile.Letter), 0.f));
				Target.SetLocation(FMath::Lerp(Target.GetLocation(), Word, Align));
			}
			const float Speed = bInBar ? PlaceSpeed : ReturnSpeed;
			Tile.Offset = FMath::VInterpTo(Tile.Offset, FVector::ZeroVector, DeltaSeconds, Speed);
			Tile.RotationOffset = FMath::QInterpTo(Tile.RotationOffset, FQuat::Identity, DeltaSeconds, Speed);
			const bool bArrived = Tile.Offset.Size() < 0.01f && Tile.RotationOffset.AngularDistance(FQuat::Identity) < 0.001f;
			if (bArrived)
			{
				Tile.Offset = FVector::ZeroVector;
				Tile.RotationOffset = FQuat::Identity;
			}
			Text->SetLetterWorldTransform(Tile.Letter, Revealed(bArrived ? Target
				: FTransform(Target.GetRotation() * Tile.RotationOffset, Target.GetLocation() + Tile.Offset), bInBar ? 1.f : Fade));
			if (bArrived && !bInBar)
			{
				// Home: it fills its key if the key is still empty, else merges into the key's new letter.
				if (KeyTile[Tile.Key] == INDEX_NONE)
				{
					KeyTile[Tile.Key] = Tile.Letter;
					KeyRespawn[Tile.Key] = -1.f;
					Tile.State = ETileState::OnKey;
					Tile.Appear = 1.f;
					Tile.bPosed = true;  // posed just now, exactly on its key
					UpdatePhantom(Tile.Key);
				}
				else
				{
					Merged.Add(Tile.Letter);
				}
			}
			break;
		}
		case ETileState::Held:
			break;  // the grab bridge poses it
		}
	}
	for (const int32 Letter : Merged)
	{
		Tiles.Remove(Letter);
		Text->RemoveLetter(Letter);  // the bridge drops it by itself
	}
}

// --- Grabbing --------------------------------------------------------------------------------

void ANameEntryActor::HandleLetterGrabbed(int32 Letter, FName Group, int32 IndexInGroup, int32 HandIndex, USkinnedMeshComponent* Hand, FVector PinchLocation)
{
	FTile* Tile = FindTile(Letter);
	if (!Tile)
	{
		return;
	}
	if (Tile->State == ETileState::OnKey)
	{
		// Full size in the hand, even if it was still growing in.
		const bool bGrowing = Tile->Appear < 1.f;
		TakeOffKey(*Tile);
		if (bGrowing)
		{
			FTransform Pose = GetText()->GetLetterWorldTransform(Letter);
			Pose.SetScale3D(FVector(LetterScale()));
			GetText()->SetLetterWorldTransform(Letter, Pose);
		}
	}
	else if (Tile->State == ETileState::InBar)
	{
		TakeOutOfBar(*Tile, /*bKeepSpace=*/true);
	}
	Tile->State = ETileState::Held;
	bAnyHeld = true;
}

void ANameEntryActor::HandleLetterReleased(int32 Letter, FName Group, int32 IndexInGroup, int32 HandIndex, USkinnedMeshComponent* Hand, FVector PinchLocation)
{
	FTile* Tile = FindTile(Letter);
	UTextRenderSubsystem* Text = GetText();
	if (!Tile || !Text)
	{
		return;
	}
	const int32 Slot = FindDropSlot(Text->GetLetterWorldTransform(Letter).GetLocation(), Letter == HoverLetter ? HoverSlot : INDEX_NONE);
	if (Slot != INDEX_NONE)
	{
		PutInBar(*Tile, Slot);
	}
	else
	{
		CloseOrigin(*Tile);  // out of the bar for good: its space closes
		SendHome(*Tile);
	}
}

void ANameEntryActor::HandleLetterHoverBegin(int32 Letter, FName Group, int32 IndexInGroup)
{
	if (FTile* Tile = FindTile(Letter))
	{
		Tile->bHovered = true;
		SetLetterColor(*Tile);
	}
}

void ANameEntryActor::HandleLetterHoverEnd(int32 Letter, FName Group, int32 IndexInGroup)
{
	if (FTile* Tile = FindTile(Letter); Tile && Tile->bHovered)
	{
		Tile->bHovered = false;
		SetLetterColor(*Tile);
	}
}

// --- Buttons and finishing -----------------------------------------------------------------------

float ANameEntryActor::KeyboardFade() const
{
	return 1.f - FMath::SmoothStep(0.f, 1.f, FMath::Clamp(FinishAlpha * 2.f, 0.f, 1.f));
}

float ANameEntryActor::LargeButtonsFade() const
{
	return FMath::SmoothStep(0.f, 1.f, FMath::Clamp(FinishAlpha * 2.f - 1.f, 0.f, 1.f));
}

float ANameEntryActor::WordAlign() const
{
	return FMath::SmoothStep(0.f, 1.f, FinishAlpha);
}

float ANameEntryActor::GetButtonPress(int32 Button) const
{
	return Button >= 0 && Button < NumButtons && ButtonPressDepthCm > 0.f
		? FMath::Clamp(Buttons[Button].Depth / ButtonPressDepthCm, 0.f, 1.f) : 0.f;
}

TArray<float> ANameEntryActor::GetWordOffsets() const
{
	TArray<float> Offsets;
	for (const int32 Letter : Slots)
	{
		if (const float* Across = WordAcross.Find(Letter))
		{
			Offsets.Add(*Across);
		}
	}
	return Offsets;
}

void ANameEntryActor::LayoutButtons()
{
	// DONE sits after the last row's keys, out to the keyboard's right edge (further, if that leaves it
	// narrower than one and three quarter keys), as tall as a key.
	const float Inset = KeyPitchCm - KeySizeCm;
	float LastRowEnd = 0.f;  // in keys, from the keyboard's left edge
	for (int32 Key = 0; Key < Keys.Len(); ++Key)
	{
		if (KeyCells[Key].Y == NumRows - 1)
		{
			LastRowEnd = FMath::Max(LastRowEnd, KeyCells[Key].X + KeyRowOffsets[Key] + 1.f);
		}
	}
	const float DoneLeft = (LastRowEnd + 0.25f) * KeyPitchCm + Inset * 0.5f;
	const float DoneRight = FMath::Max(KeyboardWidth - Inset * 0.5f, DoneLeft + 1.75f * KeyPitchCm - Inset);
	KeyboardRight = DoneRight;
	const float Bottom = -(NumRows - 1) * 0.5f * KeyPitchCm;
	const float Left = -KeyboardWidth * 0.5f;

	Buttons[DoneIndex].Frame = DoneButton;
	Buttons[DoneIndex].Face = DoneButtonFace;
	Buttons[DoneIndex].Label = DoneLabel;
	Buttons[DoneIndex].LabelScale = DoneLabelScale;
	Buttons[DoneIndex].Size = FVector2D(KeySizeCm, DoneRight - DoneLeft);
	DoneButton->SetRelativeLocationAndRotation(
		FVector(ButtonPressDepthCm + 0.5f, -(Left + (DoneLeft + DoneRight) * 0.5f), Bottom), FRotator::ZeroRotator);

	// BACK and OK share the keys' area between them, half a key apart, two rows tall.
	const float AreaLeft = Left + Inset * 0.5f;
	const float AreaRight = Left + KeyboardRight;
	const float Gap = KeyPitchCm * 0.5f;
	const float Width = FMath::Max((AreaRight - AreaLeft - Gap) * 0.5f, KeySizeCm);
	const float Height = FMath::Min(2.f * KeyPitchCm, FMath::Max(NumRows * KeyPitchCm - Inset, KeySizeCm));
	const float Middle = (AreaLeft + AreaRight) * 0.5f;
	const TPair<int32, float> Large[] = { { BackIndex, Middle - (Gap + Width) * 0.5f }, { OkIndex, Middle + (Gap + Width) * 0.5f } };
	for (const TPair<int32, float>& Each : Large)
	{
		FButton& Button = Buttons[Each.Key];
		Button.Frame = Each.Key == BackIndex ? BackButton.Get() : OkButton.Get();
		Button.Face = Each.Key == BackIndex ? BackButtonFace.Get() : OkButtonFace.Get();
		Button.Label = Each.Key == BackIndex ? BackLabel : OkLabel;
		Button.LabelScale = LargeButtonLabelScale;
		Button.Size = FVector2D(Height, Width);
		Button.Frame->SetRelativeLocationAndRotation(FVector(ButtonPressDepthCm + 0.5f, -Each.Value, 0.f), FRotator::ZeroRotator);
	}

	// Each face's material: the panels' rounded look, in the buttons' colours.
	for (FButton& Button : Buttons)
	{
		UMaterialInterface* Parent = BackgroundMaterial ? BackgroundMaterial.Get() : FallbackBackgroundMaterial.Get();
		if (!Parent)
		{
			continue;
		}
		UMaterialInstanceDynamic* Look = Cast<UMaterialInstanceDynamic>(Button.Face->GetMaterial(0));
		if (!Look || Look->Parent != Parent)
		{
			Look = Button.Face->CreateDynamicMaterialInstance(0, Parent);
		}
		Look->SetScalarParameterValue(TEXT("CornerRadius"), FMath::Min(BackgroundCornerRadiusCm, Button.Size.GetMin() * 0.5f));
		Look->SetScalarParameterValue(TEXT("BorderWidth"), BackgroundEdgeWidthCm);
		Button.DrawnVisible = -1.f;  // redraw
	}
}

TArray<float> ANameEntryActor::LayOut(const FString& Text, float Scale, float& OutWidth)
{
	// HVPText sets the line itself, in a scratch group with the letters' style: its advances, kerning
	// and spaces exactly as it would draw them.
	TArray<float> Across;
	OutWidth = 0.f;
	UTextRenderSubsystem* TextSystem = GetText();
	if (!TextSystem || Text.TrimStartAndEnd().IsEmpty())
	{
		return Across;
	}
	FTextGroupStyle Style;
	Style.Font = Font;
	Style.Technique = LetterTechnique;
	Style.CapHeightCm = LetterCapHeightCm;
	TextSystem->SetGroupStyle(LayoutGroup, Style);
	TextSystem->SetGroupText(LayoutGroup, Text, FVector::ZeroVector, Scale, ETextAnchor::Center);
	for (const FTransform& Letter : TextSystem->GetGroupLetterWorldTransforms(LayoutGroup))
	{
		Across.Add(-Letter.GetLocation().Y);
	}
	OutWidth = TextSystem->MeasureText(LayoutGroup, Text, Scale).X;
	TextSystem->RemoveGroup(LayoutGroup);
	return Across;
}

void ANameEntryActor::BuildButtonLabels()
{
	UTextRenderSubsystem* Text = GetText();
	if (!Text)
	{
		return;
	}
	Text->RemoveGroup(ButtonGroup);
	FTextGroupStyle Style;
	Style.Font = Font;
	Style.Technique = LetterTechnique;
	Style.CapHeightCm = LetterCapHeightCm;
	Text->SetGroupStyle(ButtonGroup, Style);
	for (FButton& Button : Buttons)
	{
		float Width;
		Button.LetterAcross = LayOut(Button.Label, Button.LabelScale, Width);
		Button.Letters.Reset();
		for (const TCHAR C : Button.Label)
		{
			if (FChar::IsWhitespace(C))
			{
				continue;
			}
			FTextLetter New;
			New.Character = FString(1, &C);
			New.Transform = FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector);
			New.CustomData = { ButtonLabelColor.R, ButtonLabelColor.G, ButtonLabelColor.B };
			Button.Letters.Add(Text->GetGroupLetterIndex(ButtonGroup, Text->AddGroupLetter(ButtonGroup, New)));
		}
		Button.Letters.SetNum(FMath::Min(Button.Letters.Num(), Button.LetterAcross.Num()));
		Button.DrawnVisible = -1.f;
	}
}

void ANameEntryActor::SetWord()
{
	// The bar's letters as one word, spaces kept, set by the font.
	WordAcross.Reset();
	float Width = 0.f;
	const TArray<float> Across = LayOut(GetEnteredName(), 1.f, Width);
	int32 Next = 0;
	for (const int32 Letter : Slots)
	{
		if (Letter != INDEX_NONE && Across.IsValidIndex(Next))
		{
			WordAcross.Add(Letter, Across[Next++]);
		}
	}
	WordWidth = Width;
}

bool ANameEntryActor::FinishName()
{
	if (bFinished || GetLetterCountInBar() == 0)
	{
		return false;
	}
	WithdrawLetters();  // out of every hand, nothing grabbable until editing resumes
	bFinished = true;
	bConfirmed = false;
	SetWord();
	OnNameFinished.Broadcast(GetEnteredName());
	return true;
}

bool ANameEntryActor::ResumeEditing()
{
	if (!bFinished)
	{
		return false;
	}
	bFinished = false;
	bConfirmed = false;
	OnEditingResumed.Broadcast();
	return true;
}

bool ANameEntryActor::ConfirmName()
{
	if (!bFinished)
	{
		return false;
	}
	bConfirmed = true;
	OnNameConfirmed.Broadcast(GetEnteredName());
	return true;
}

void ANameEntryActor::UpdateFinish(float DeltaSeconds)
{
	const float Target = bFinished ? 1.f : 0.f;
	if (FinishAlpha != Target)
	{
		const float Step = FinishSeconds > 0.f ? DeltaSeconds / FinishSeconds : 1.f;
		FinishAlpha = Target > FinishAlpha ? FMath::Min(FinishAlpha + Step, Target) : FMath::Max(FinishAlpha - Step, Target);
	}
	if (FinishAlpha != AppliedFinishAlpha)
	{
		ApplyGrids();
	}
	// Back to editing: the letters are grabbable again once the keyboard is all back.
	if (!bFinished && FinishAlpha <= 0.f && !bGrabbablesLive && IsFullyShown())
	{
		bGrabbablesLive = true;
		SubmitGrabbables();
	}
}

void ANameEntryActor::GatherTouches(TArray<TPair<int32, FVector>>& Out) const
{
	// Every fingertip of every hand HandGrab found, keyed by hand and digit; then the touch points.
	if (const UHandGrabSubsystem* Grab = GetWorld()->GetSubsystem<UHandGrabSubsystem>())
	{
		TArray<FVector> Tips;
		for (int32 Hand = 0; Hand < Grab->GetHandCount(); ++Hand)
		{
			if (Grab->GetFingertips(Hand, Tips))
			{
				// Thumb, index, middle, ring, pinky: with a full hand, the index alone.
				const bool bIndexOnly = bPressWithIndexFingerOnly && Tips.Num() >= 2;
				for (int32 Tip = bIndexOnly ? 1 : 0; Tip < (bIndexOnly ? 2 : Tips.Num()); ++Tip)
				{
					Out.Emplace(Hand * 64 + Tip, Tips[Tip]);
				}
			}
		}
	}
	for (int32 Point = 0; Point < TouchPoints.Num(); ++Point)
	{
		Out.Emplace(100000 + Point, TouchPoints[Point]);
	}
}

void ANameEntryActor::UpdateButtons(float DeltaSeconds)
{
	// A stereo button, simpler: a fingertip that came at a face from the front pushes it in; past
	// PressThreshold of its travel it presses, and it must come back out past ReleaseThreshold before
	// it can again. Fingertips that reach it from the side or behind are ignored.
	TArray<TPair<int32, FVector>> Touches;
	GatherTouches(Touches);
	ButtonClock += DeltaSeconds;
	const float Now = ButtonClock;
	const float Scale = LetterScale();
	for (int32 Index = 0; Index < NumButtons; ++Index)
	{
		FButton& Button = Buttons[Index];
		Button.Visible = Scale * (Index == DoneIndex ? KeyboardFade() : LargeButtonsFade());
		Button.bEnabled = Index == DoneIndex ? GetLetterCountInBar() > 0 && !bFinished : bFinished;
		Button.EnabledAlpha = FMath::FInterpConstantTo(Button.EnabledAlpha, Button.bEnabled ? 1.f : 0.f, DeltaSeconds, 3.f);
		const bool bPressable = Button.bEnabled && Button.Visible >= 1.f && IsFullyShown();
		if (bPressable && !Button.bWasPressable)
		{
			Button.PressableSince = Now;  // just appeared: fingers already there don't count yet
		}
		Button.bWasPressable = bPressable;
		const bool bEngaged = bPressable && Now - Button.PressableSince >= EngageDelaySeconds;

		float Push = 0.f;
		if (bEngaged && Button.Frame)
		{
			const FTransform Frame = Button.Frame->GetComponentTransform();
			const float Radius = FingertipRadiusCm;
			for (const TPair<int32, FVector>& Touch : Touches)
			{
				const FVector Local = Frame.InverseTransformPosition(Touch.Value);
				const bool bOver = FMath::Abs(Local.Y) <= Button.Size.Y * 0.5f + Radius
					&& FMath::Abs(Local.Z) <= Button.Size.X * 0.5f + Radius;
				const float Front = Local.X - Radius;  // how far the pad is in front of the resting face
				if (!bOver || Front > 6.f)
				{
					Button.Armed.Remove(Touch.Key);
					continue;
				}
				if (Front >= ArmClearanceCm)
				{
					Button.Armed.Add(Touch.Key);  // coming at it from in front: may push it now
					continue;
				}
				if (Front >= 0.f)
				{
					continue;  // touching or just short of it: no push, and no arming either
				}
				if (!Button.Armed.Contains(Touch.Key) || -Front > ButtonPressDepthCm + 6.f)
				{
					Button.Armed.Remove(Touch.Key);  // came from behind or the side, or went right through
					continue;
				}
				Push = FMath::Max(Push, -Front);
			}
		}
		else
		{
			Button.Armed.Reset();
		}
		Push = FMath::Min(Push, ButtonPressDepthCm);
		Button.Depth = Push >= Button.Depth ? Push : FMath::FInterpTo(Button.Depth, Push, DeltaSeconds, ButtonReturnSpeed);

		const float Amount = ButtonPressDepthCm > 0.f ? Push / ButtonPressDepthCm : 0.f;
		if (!Button.bDown && bEngaged && Amount >= PressThreshold && Now - Button.LastPress >= PressCooldownSeconds)
		{
			Button.bDown = true;
			Button.LastPress = Now;
			PressButton(Index);
		}
		else if (Button.bDown && Amount < ReleaseThreshold)
		{
			Button.bDown = false;
		}
		Button.Flash = FMath::Max(Button.Flash - DeltaSeconds * 2.f, Button.bDown ? 0.25f : 0.f);
		DrawButton(Button, /*bForce=*/false);
	}
}

void ANameEntryActor::PressButton(int32 Which)
{
	if (Which < 0 || Which >= NumButtons)
	{
		return;
	}
	FButton& Button = Buttons[Which];
	const bool bDone = Which == DoneIndex ? FinishName() : Which == BackIndex ? ResumeEditing() : ConfirmName();
	if (!bDone)
	{
		return;
	}
	UE_LOG(LogNameEntry, Log, TEXT("%s: %s pressed (depth %.1f cm)"), *GetName(), *Button.Label, Button.Depth);
	Button.Flash = 0.6f;
	if (PressSound && Button.Frame && GetWorld() && GetWorld()->IsGameWorld())
	{
		UGameplayStatics::PlaySoundAtLocation(this, PressSound, Button.Frame->GetComponentLocation());
	}
}

void ANameEntryActor::DrawButton(FButton& Button, bool bForce)
{
	if (!Button.Frame || !Button.Face)
	{
		return;
	}
	const bool bChanged = bForce || Button.Visible != Button.DrawnVisible || Button.Depth != Button.DrawnDepth
		|| Button.Flash != Button.DrawnFlash || Button.EnabledAlpha != Button.DrawnEnabled;
	if (!bChanged)
	{
		return;
	}
	Button.DrawnVisible = Button.Visible;
	Button.DrawnDepth = Button.Depth;
	Button.DrawnFlash = Button.Flash;
	Button.DrawnEnabled = Button.EnabledAlpha;

	const float Scale = Button.Visible;
	const bool bShown = Scale > 0.f;
	Button.Face->SetVisibility(bShown);
	if (bShown)
	{
		// The face sinks along the frame's -X as it is pushed; it grows in and out with its fade.
		Button.Face->SetRelativeTransform(FTransform(FRotator(-90.f, 0.f, 0.f), FVector(-Button.Depth, 0.f, 0.f),
			FVector(Button.Size.X * Scale / 100.f, Button.Size.Y * Scale / 100.f, 1.f)));
		if (UMaterialInstanceDynamic* Look = Cast<UMaterialInstanceDynamic>(Button.Face->GetMaterial(0)))
		{
			const float Dim = FMath::Lerp(0.6f, 1.f, Button.EnabledAlpha);
			const FLinearColor Fill = FMath::Lerp(ButtonFillColor, ButtonPressedColor, Button.Flash);
			Look->SetVectorParameterValue(TEXT("Size"), FLinearColor(Button.Size.X * Scale, Button.Size.Y * Scale, 0.f));
			Look->SetVectorParameterValue(TEXT("FillColor"), Fill);
			Look->SetVectorParameterValue(TEXT("EdgeColor"), ButtonEdgeColor * Dim);
			Look->SetScalarParameterValue(TEXT("FillOpacity"), ButtonOpacity * Dim);
			Look->SetVectorParameterValue(TEXT("Color"), Fill);  // the fallback's tint
		}
	}

	UTextRenderSubsystem* Text = GetText();
	if (!Text)
	{
		return;
	}
	// The label rides the face, a hair in front of it.
	const FTransform Frame = Button.Frame->GetComponentTransform();
	const FLinearColor Color = ButtonLabelColor * FMath::Lerp(0.6f, 1.f, Button.EnabledAlpha);
	for (int32 Index = 0; Index < Button.Letters.Num(); ++Index)
	{
		const FVector Local(0.3f - Button.Depth, -Button.LetterAcross[Index] * Scale, 0.f);
		Text->SetLetterWorldTransform(Button.Letters[Index],
			FTransform(FQuat::Identity, Local, FVector(Button.LabelScale * Scale)) * Frame);
		Text->SetLetterCustomDataVector(Button.Letters[Index], 0, ColorVector(Color));
	}
}
