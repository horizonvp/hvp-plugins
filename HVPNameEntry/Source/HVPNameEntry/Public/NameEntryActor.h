#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TextRenderTypes.h"
#include "NameEntryActor.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class ULetterFontAsset;
class UMaterialInterface;
class USkinnedMeshComponent;
class USoundBase;
class UStaticMesh;
class UTextGrabBridge;
class UTextRenderSubsystem;

// The name in the entry bar changed: a letter went in, came out or moved. Name is the bar's letters
// in order, an empty space between two letters read as a space.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FNameEntryChanged, const FString&, Name);

// Show or Hide has finished.
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FNameEntryAppearance);

// Name entry drawn with HVPText: a keyboard of letters to pull from and an entry bar to drop them in.
//
// The keyboard floats on its own panel, a key per character of KeyRows (a number row over QWERTY by
// default), each sitting in a thin outlined key. Pinch a letter off its key and carry it to the entry
// bar above: a
// marker shows the space it would go in, and if a letter is there the bar makes room (see below).
// Let go and it drops in. Let go anywhere else and it drifts back to its key. A key left empty shows a
// phantom of its letter, and a new letter grows back on it after RespawnSeconds, or as soon as the
// pulled one is dropped into the bar. A letter that drifts home to a key that already has its letter
// again merges into it.
//
// The bar is a row of spaces. Dropped on an empty space (past the last letter too), a letter just
// fills it; dropped on a letter, it is inserted there and everything after moves along by one,
// spaces included. A letter picked up from the bar keeps its space open while it is carried; when it
// is dropped (back in the bar, or anywhere else, to go home) that space closes, as moving a letter in
// text does. Empty spaces between letters are spaces in the name. The bar has InitialSlots spaces to
// start with and always keeps TrailingBlanks empty ones after the last letter. While a hand holds a
// letter it only grows to the right, its left end staying put; once no hand holds one, leading empty
// spaces go and it eases back to the middle of its frame.
//
// Three buttons, pressed with a fingertip like a stereo button (simpler: a flat face that sinks as it
// is pushed, firing past PressThreshold of its travel): DONE sits at the keyboard's bottom right. It
// finishes the name: the bar's grid fades, the letters close up into the word set with the font's
// kerning, and the bar shrinks to fit it, while the keyboard fades and gives way to two large
// buttons, BACK (which undoes it all) and OK (OnNameConfirmed).
//
// Layout: the actor's origin is the keyboard's, and its +X faces the player (HVPText's convention:
// letters face their frame's +X). Move the KeyboardPanel and EntryBar components to place the two.
// Both panels take the same rounded backdrop as the spelling panel when BackgroundMaterial is set
// (it reads Size, CornerRadius, BorderWidth, FillColor, EdgeColor and FillOpacity); without one, a
// flat box in BackgroundColor stands in. The font is HVPText's Default Font unless Font is set.
//
// Show and Hide bring everything in and out in stages, as the spelling actor does: the letters
// scale, the backdrops grow from a line, the outlines and phantoms fade.
UCLASS(Blueprintable, ClassGroup=(HVP), meta=(DisplayName="Name Entry"))
class HVPNAMEENTRY_API ANameEntryActor : public AActor
{
	GENERATED_BODY()

public:
	ANameEntryActor();

	// --- Name ---

	/** The font for every letter. Empty: HVP Text's Default Font (Project Settings > Plugins > HVP Text). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry")
	TObjectPtr<ULetterFontAsset> Font;

	/** The bar takes at most this many letters; more are sent back to the keyboard. 0: no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry", meta = (ClampMin = "0"))
	int32 MaxLength = 0;

	/** The bar's letters, in order: an empty space between two letters is a space, empty spaces at
	    either end are left out. */
	UFUNCTION(BlueprintPure, Category = "Name Entry")
	FString GetEnteredName() const;

	/** Puts a letter for Character into the bar's space Slot (negative: the space after the last letter),
	    as if it had been pulled from its key and dropped there. False if the keyboard has no such letter
	    or the bar is full. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	bool InsertLetter(const FString& Character, int32 Slot = -1);

	/** Sends the letter in the bar's space Slot back to the keyboard. Its space closes up. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	bool RemoveLetterAt(int32 Slot);

	/** Moves the letter in space From to space To, as if it were carried there and dropped. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	bool MoveLetter(int32 From, int32 To);

	/** Sends every letter in the bar back to the keyboard. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	void ClearName();

	UPROPERTY(BlueprintAssignable, Category = "Name Entry")
	FNameEntryChanged OnNameChanged;

	/** DONE: the name is set as a word and the keyboard gives way to BACK and OK. False while the bar
	    is empty, or already finished. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	bool FinishName();

	/** BACK: undoes FinishName, back to editing. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	bool ResumeEditing();

	/** OK: the finished name is confirmed (OnNameConfirmed). Only once finished. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry")
	bool ConfirmName();

	UFUNCTION(BlueprintPure, Category = "Name Entry")
	bool IsNameFinished() const { return bFinished; }

	UFUNCTION(BlueprintPure, Category = "Name Entry")
	bool IsNameConfirmed() const { return bConfirmed; }

	/** DONE was pressed: the name, as it is set. */
	UPROPERTY(BlueprintAssignable, Category = "Name Entry")
	FNameEntryChanged OnNameFinished;

	/** BACK was pressed: editing again. */
	UPROPERTY(BlueprintAssignable, Category = "Name Entry")
	FNameEntryAppearance OnEditingResumed;

	/** OK was pressed: the name. */
	UPROPERTY(BlueprintAssignable, Category = "Name Entry")
	FNameEntryChanged OnNameConfirmed;

	// --- Debug ---

	/** What Debug Type Name types. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Name Entry|Debug")
	FString DebugName = TEXT("ALEX");

	/** Debug: clears the bar and types DebugName into it, letter by letter from the keyboard, as if each
	    had been dropped there. While playing only: select the actor in the play world's outliner. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Name Entry|Debug")
	void DebugTypeName();

	/** Debug: sends every letter in the bar back to the keyboard. While playing only. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Name Entry|Debug")
	void DebugClearName();

	/** Debug: presses DONE, as a finger would. While playing only. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Name Entry|Debug")
	void DebugPressDone();

	/** Debug: presses BACK. While playing only. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Name Entry|Debug")
	void DebugPressBack();

	/** Debug: presses OK. While playing only. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Name Entry|Debug")
	void DebugPressOk();

	// --- Appearance ---

	/** Shown from the start. Off: hidden until Show is called. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Appearance")
	bool bStartShown = true;

	/** How long the letters take to scale up from nothing, or down to it, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Appearance", meta = (ClampMin = "0"))
	float LetterScaleSeconds = 0.3f;

	/** How long the backdrops take as vertical lines, growing to full height (or shrinking back),
	    seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Appearance", meta = (ClampMin = "0"))
	float BackdropLineSeconds = 0.15f;

	/** How long the backdrops take to widen out from the line to full width, or narrow back, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Appearance", meta = (ClampMin = "0"))
	float BackdropWidenSeconds = 0.45f;

	/** How long the outlines and phantom letters take to fade in or out, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Appearance", meta = (ClampMin = "0"))
	float GridFadeSeconds = 0.35f;

	/** Bring it in: letters, then backdrops, then outlines. From wherever a Hide had got to. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry|Appearance")
	void Show(bool bImmediately = false);

	/** Take it away: letters, then outlines, then backdrops. Held letters go back to the keyboard. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry|Appearance")
	void Hide(bool bImmediately = false);

	/** Shown, or showing. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Appearance")
	bool IsShownOrShowing() const { return bWantShown; }

	/** Every stage of Show finished: the letters can be grabbed. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Appearance")
	bool IsFullyShown() const { return bWantShown && bRevealSettled; }

	/** Every stage of Hide finished: nothing is drawn. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Appearance")
	bool IsFullyHidden() const { return !bWantShown && bRevealSettled; }

	UPROPERTY(BlueprintAssignable, Category = "Name Entry|Appearance")
	FNameEntryAppearance OnShown;

	UPROPERTY(BlueprintAssignable, Category = "Name Entry|Appearance")
	FNameEntryAppearance OnHidden;

	// --- Letters ---

	/** Every letter's capital height, on the keys and in the bar, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Letters", meta = (ClampMin = "0.5"))
	float LetterCapHeightCm = 4.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Letters")
	ETextRenderTechnique LetterTechnique = ETextRenderTechnique::GlyphMesh;

	/** A letter on its key, or on its way back to one. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Letters")
	FLinearColor KeyColor = FLinearColor::White;

	/** A letter an open hand is in reach of. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Letters")
	FLinearColor HoverColor = FLinearColor(1.f, 0.85f, 0.4f);

	/** A letter in the bar. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Letters")
	FLinearColor PlacedColor = FLinearColor(0.75f, 0.9f, 1.f);

	// --- Keyboard ---

	/** The keyboard's frame: rows run along its -Y (left to right as seen from +X), letters face +X. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	TObjectPtr<USceneComponent> KeyboardPanel;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	TObjectPtr<UInstancedStaticMeshComponent> KeyOutlines;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	TObjectPtr<UStaticMeshComponent> KeyboardBackground;

	/** The keys, top row first. Letters and digits: anything else, and a character already on the
	    keyboard, is dropped. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	TArray<FString> KeyRows = { TEXT("1234567890"), TEXT("QWERTYUIOP"), TEXT("ASDFGHJKL"), TEXT("ZXCVBNM") };

	/** How far each row starts to the right of the first, in keys (a physical keyboard's stagger). Rows
	    past the end of this list start where the first does. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	TArray<float> RowOffsets = { 0.f, 0.5f, 0.75f, 1.25f };

	/** From one key's centre to the next, across and up, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard", meta = (ClampMin = "1"))
	float KeyPitchCm = 8.f;

	/** A key's outline, a square this wide, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard", meta = (ClampMin = "0.5"))
	float KeySizeCm = 6.5f;

	/** A key whose letter was pulled grows a new one after this long, seconds (sooner, if the pulled
	    letter is dropped in the bar first). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard", meta = (ClampMin = "0"))
	float RespawnSeconds = 1.f;

	/** How long a key's new letter takes to grow from nothing, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard", meta = (ClampMin = "0"))
	float RespawnGrowSeconds = 0.25f;

	/** MSDF quads glow: an empty key's phantom letter. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	ETextRenderTechnique PhantomTechnique = ETextRenderTechnique::MSDF;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Keyboard")
	FLinearColor PhantomColor = FLinearColor(0.1f, 0.35f, 1.f);

	// --- Entry bar ---

	/** The bar's frame: its spaces run along its -Y, centred on it, letters face +X. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar")
	TObjectPtr<USceneComponent> EntryBar;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar")
	TObjectPtr<UInstancedStaticMeshComponent> BarLines;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar")
	TObjectPtr<UStaticMeshComponent> BarBackground;

	/** One space of the bar, across and up, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar")
	FVector2D CellSizeCm = FVector2D(6.f, 8.f);

	/** The spaces an empty bar has. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar", meta = (ClampMin = "1"))
	int32 InitialSlots = 5;

	/** The bar grows to always keep this many empty spaces after its last letter. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar", meta = (ClampMin = "0"))
	int32 TrailingBlanks = 3;

	/** How quickly the bar widens and narrows to its spaces (FInterpTo speed). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Entry Bar", meta = (ClampMin = "0.1"))
	float ResizeSpeed = 10.f;

	/** The bar's spaces now: max(InitialSlots, the last letter's space + 1 + TrailingBlanks), counting a
	    letter being carried over it. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Entry Bar")
	int32 GetSlotCount() const;

	/** Where a letter in the bar's space Slot sits, in the world. Space 0 is the left end. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Entry Bar")
	FTransform GetSlotTransform(int32 Slot) const;

	/** The space a carried letter would drop into now, or -1. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Entry Bar")
	int32 GetDropPreviewSlot() const { return HoverSlot; }

	// --- Panels: the look both share ---

	/** How far each backdrop reaches beyond its keys or spaces on every side, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels", meta = (ClampMin = "0"))
	float BackgroundPaddingCm = 2.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels", meta = (ClampMin = "0"))
	float BackgroundCornerRadiusCm = 2.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels", meta = (ClampMin = "0"))
	float BackgroundEdgeWidthCm = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels")
	FLinearColor BackgroundColor = FLinearColor(0.004f, 0.012f, 0.05f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels")
	FLinearColor BackgroundEdgeColor = FLinearColor(0.2f, 0.55f, 1.f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels", meta = (ClampMin = "0", ClampMax = "1"))
	float BackgroundOpacity = 0.85f;

	/** Reads Size, CornerRadius, BorderWidth, FillColor, EdgeColor and FillOpacity, as the spelling
	    panel's backdrop does. Empty: a flat box in BackgroundColor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels")
	TObjectPtr<UMaterialInterface> BackgroundMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels", meta = (ClampMin = "0.01"))
	float GridLineThicknessCm = 0.15f;

	/** Unlit, colour from per instance custom data 0-2. Empty: HVP Text's Glyph Mesh Material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels")
	TObjectPtr<UMaterialInterface> GridMaterial;

	/** The keys' outlines and the bar's spaces. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Panels")
	FLinearColor GridColor = FLinearColor(0.15f, 0.45f, 1.f);

	// --- Interaction ---

	/** A carried letter this close in front of or behind the bar, cm, is over it: the bar shows where it
	    would go, and letting go drops it in. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction", meta = (ClampMin = "0"))
	float DropDepthCm = 15.f;

	/** ...and within this far beyond the bar's ends and its top and bottom edges, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction", meta = (ClampMin = "0"))
	float DropMarginCm = 6.f;

	/** Once over the bar, a carried letter stays over it until this many times further out (so a hand's
	    wobble at the edge doesn't flicker it in and out). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction", meta = (ClampMin = "1"))
	float DropZoneHold = 1.5f;

	/** The space a carried letter is over changes only once it is this far past the middle between two
	    spaces, in spaces (0: no hysteresis). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction", meta = (ClampMin = "0", ClampMax = "0.45"))
	float SlotHysteresis = 0.25f;

	/** VInterpTo speed of a letter drifting back to the keyboard. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction", meta = (ClampMin = "0.1"))
	float ReturnSpeed = 6.f;

	/** VInterpTo speed of a letter easing into, or along, the bar. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction", meta = (ClampMin = "0.1"))
	float PlaceSpeed = 14.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Interaction")
	TObjectPtr<UTextGrabBridge> GrabBridge;

	// --- Buttons ---

	/** DONE, at the keyboard's bottom right, after its last row. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<USceneComponent> DoneButton;

	/** BACK, the left of the two large buttons that replace the keys once the name is finished. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<USceneComponent> BackButton;

	/** OK, the right of the two. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<USceneComponent> OkButton;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<UStaticMeshComponent> DoneButtonFace;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<UStaticMeshComponent> BackButtonFace;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<UStaticMeshComponent> OkButtonFace;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FString DoneLabel = TEXT("DONE");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FString BackLabel = TEXT("BACK");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FString OkLabel = TEXT("OK");

	/** DONE's label, as a multiple of the letters' size. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0.1"))
	float DoneLabelScale = 0.6f;

	/** BACK's and OK's labels, as a multiple of the letters' size. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0.1"))
	float LargeButtonLabelScale = 1.2f;

	/** How far a face sinks under a fingertip, cm: it floats this far above the keyboard's panel. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0.2"))
	float ButtonPressDepthCm = 2.5f;

	/** How far in (of ButtonPressDepthCm) a face must be pushed to press, 0-1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0.05", ClampMax = "1"))
	float PressThreshold = 0.8f;

	/** How far back out it must come before it can press again, 0-1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0", ClampMax = "1"))
	float ReleaseThreshold = 0.4f;

	/** Least time between two presses of a button, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0"))
	float PressCooldownSeconds = 0.3f;

	/** Only the index fingertips press (as the stereo button), not every finger of the hand. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	bool bPressWithIndexFingerOnly = true;

	/** A fingertip must come at a face from at least this far in front before it can push it, cm: a
	    finger already resting at the face never presses it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0"))
	float ArmClearanceCm = 1.5f;

	/** A button that has just appeared (or just become pressable) ignores fingers this long, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0"))
	float EngageDelaySeconds = 0.25f;

	/** The finger pad's radius ahead of each tracked fingertip, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0"))
	float FingertipRadiusCm = 1.2f;

	/** How quickly a face springs back once the finger leaves (FInterpTo speed). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0.1"))
	float ButtonReturnSpeed = 12.f;

	/** How long DONE's (and BACK's) change takes: grid out, word set, keyboard out, buttons in, seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0"))
	float FinishSeconds = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FLinearColor ButtonFillColor = FLinearColor(0.02f, 0.09f, 0.3f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FLinearColor ButtonEdgeColor = FLinearColor(0.3f, 0.7f, 1.f);

	/** The fill as a press lands, fading back (only part of the way: a soft highlight). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FLinearColor ButtonPressedColor = FLinearColor(0.08f, 0.26f, 0.65f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	FLinearColor ButtonLabelColor = FLinearColor(0.85f, 0.95f, 1.f);

	/** The faces' fill opacity (the edge stays solid). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons", meta = (ClampMin = "0", ClampMax = "1"))
	float ButtonOpacity = 0.55f;

	/** Played where a button is pressed. None: silent. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Name Entry|Buttons")
	TObjectPtr<USoundBase> PressSound;

	/** Further world points that press buttons as fingertips do (controllers, tests). Replaces the
	    previous set. */
	UFUNCTION(BlueprintCallable, Category = "Name Entry|Buttons")
	void SetTouchPoints(const TArray<FVector>& WorldPoints) { TouchPoints = WorldPoints; }

	/** How far in a button's face is, 0-1: 0 DONE, 1 BACK, 2 OK. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Buttons")
	float GetButtonPress(int32 Button) const;

	/** The bar's width now, cm (easing to its spaces, or to the finished word). */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Entry Bar")
	float GetBarWidth() const { return ShownBarWidth; }

	/** Where the finished word's letters sit across the bar, cm from its middle (-Y), in order. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Entry Bar")
	TArray<float> GetWordOffsets() const;

	/** The letter sitting on Character's key (the text subsystem's letter index), or -1 while the key
	    is empty. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Interaction")
	int32 GetKeyLetter(const FString& Character) const;

	/** The bar's spaces up to its last letter: the letter in each (the text subsystem's letter index),
	    or -1 for an empty space. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Interaction")
	TArray<int32> GetBarLetters() const { return Slots; }

	/** The letters in the bar (not counting empty spaces). */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Interaction")
	int32 GetLetterCountInBar() const;

	/** Every letter this actor draws, on keys, in the bar, held or on its way somewhere. */
	UFUNCTION(BlueprintPure, Category = "Name Entry|Interaction")
	int32 GetLetterCount() const { return Tiles.Num(); }

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	enum class ETileState : uint8
	{
		OnKey,      // sitting on its key (growing in, while Appear < 1)
		Held,       // in a hand: HandGrab (through the grab bridge) poses it
		Returning,  // let go away from the bar: drifting back to its key, to fill it or merge
		InBar,      // in the bar, easing to its space
	};

	struct FTile
	{
		int32 Letter = INDEX_NONE;  // the text subsystem's letter index
		TCHAR Char = TEXT(' ');
		int32 Key = INDEX_NONE;     // its character's key: where it sits, or goes back to
		ETileState State = ETileState::OnKey;
		bool bHovered = false;
		float Appear = 1.f;         // 0-1, linear in time: a key's new letter growing in
		bool bPosed = false;        // on its key: its pose there is drawn and current
		int32 BarOrigin = INDEX_NONE;  // held, picked up from the bar: the space it left open
		// Returning or in the bar: how far it still is from where it is going, easing to nothing.
		FVector Offset = FVector::ZeroVector;
		FQuat RotationOffset = FQuat::Identity;
	};

	/** One of the two panels' look: its frame, backdrop and lines. */
	struct FPanel
	{
		USceneComponent* Frame = nullptr;
		UStaticMeshComponent* Background = nullptr;
		UInstancedStaticMeshComponent* Lines = nullptr;
		/** The backdrop's full size: up the panel, across it, cm. */
		FVector2D BackingSize = FVector2D::ZeroVector;
		/** Where the backdrop's middle is across the panel, cm (the bar grows to one side). */
		float CenterAcross = 0.f;
		/** The lines' visibility beyond GridReveal: they fade away when the name is finished. */
		float LineFade = 1.f;
	};

	enum EButton { DoneIndex = 0, BackIndex = 1, OkIndex = 2, NumButtons = 3 };

	/** A pressable face: a rounded plane and its label's letters, floating above the keyboard. */
	struct FButton
	{
		USceneComponent* Frame = nullptr;
		UStaticMeshComponent* Face = nullptr;
		FString Label;
		float LabelScale = 1.f;
		FVector2D Size = FVector2D::ZeroVector;  // up, across, cm
		TArray<int32> Letters;                   // the label's text subsystem letters
		TArray<float> LetterAcross;              // each one's place across the face, cm (-Y)
		float Visible = 0.f;                     // 0-1, eased: its scale
		bool bEnabled = true;
		float EnabledAlpha = 1.f;                // eased toward bEnabled: it dims and lights softly
		bool bWasPressable = false;
		float PressableSince = 0.f;
		float Depth = 0.f;                       // how far in the face is, cm
		bool bDown = false;
		float LastPress = -1000.f;
		float Flash = 0.f;
		TSet<int32> Armed;                       // fingertips that came at it from the front
		// What was last drawn.
		float DrawnVisible = -1.f;
		float DrawnDepth = -1.f;
		float DrawnFlash = -1.f;
		float DrawnEnabled = -1.f;
	};

	UFUNCTION()
	void HandleLetterGrabbed(int32 Letter, FName Group, int32 IndexInGroup, int32 HandIndex, USkinnedMeshComponent* Hand, FVector PinchLocation);

	UFUNCTION()
	void HandleLetterReleased(int32 Letter, FName Group, int32 IndexInGroup, int32 HandIndex, USkinnedMeshComponent* Hand, FVector PinchLocation);

	UFUNCTION()
	void HandleLetterHoverBegin(int32 Letter, FName Group, int32 IndexInGroup);

	UFUNCTION()
	void HandleLetterHoverEnd(int32 Letter, FName Group, int32 IndexInGroup);

	UTextRenderSubsystem* GetText() const;
	FPanel KeyboardLook() const;
	FPanel BarLook() const;

	/** KeyRows cleaned: the keys' characters in order, and each one's row and column. */
	void BuildKeys();
	/** A key's centre in the keyboard's frame. */
	FVector KeyLocation(int32 Key) const;
	FTransform KeyTransform(int32 Key) const;
	/** The bar's left end, across its frame, cm (eased: it recentres when no hand holds a letter). */
	float BarLeft() const;
	FVector SlotLocation(int32 Slot) const;

	void BuildKeyboardLook();
	void BuildBarLines();
	void ApplyBackground(const FPanel& Panel, float Reveal);
	void ApplyLineColors(const FPanel& Panel);
	/** The marker under the space a carried letter would drop into: the bar lines' last instance. */
	void UpdateDropMarker();
	void ApplyPhantoms();
	/** Shows Key's phantom while it has no letter, or its letter is still growing in. */
	void UpdatePhantom(int32 Key);

	void BuildLetters();
	void RemoveLetters();
	/** A new letter on Key, growing in from nothing unless bAtOnce. */
	FTile* SpawnKeyLetter(int32 Key, bool bAtOnce);
	void SubmitGrabbables();
	void SetLetterColor(const FTile& Tile);
	FTile* FindTile(int32 Letter) { return Tiles.Find(Letter); }

	/** Off its key: the key empties, and grows a new letter in RespawnSeconds. */
	void TakeOffKey(FTile& Tile);
	/** Out of the bar: its space kept open (picked up, see BarOrigin) or closed up. */
	void TakeOutOfBar(FTile& Tile, bool bKeepSpace);
	/** A letter picked up from the bar is out of it for good: the space it left open closes. */
	void CloseOrigin(FTile& Tile);
	/** Into the bar's space Slot, making room there, easing from wherever it is. A key it left empty
	    grows its letter now. */
	void PutInBar(FTile& Tile, int32 Slot);
	/** Back to its key, easing from wherever it is. */
	void SendHome(FTile& Tile);
	/** Records where the letter is relative to Target, for Tick to ease away. */
	void SetEaseFrom(FTile& Tile, const FTransform& Target);
	/** Where every bar letter shows (its space, or where it makes room for a carried letter); letters
	    whose space changed ease to it from wherever they are. */
	void UpdateLayout();
	void NotifyNameChanged();

	/** The bar space a letter at World would drop into, or INDEX_NONE when it is not over the bar (or
	    the bar is full). Current is the space it was over last frame, for hysteresis. */
	int32 FindDropSlot(const FVector& World, int32 Current) const;
	/** Shows where the first held letter over the bar would go, or stops showing it. */
	void UpdateHeldLetters();
	FTransform BarTarget(int32 Letter) const;

	void UpdateRespawns(float DeltaSeconds);
	void UpdateBarWidth(float DeltaSeconds, bool bImmediately);
	void UpdateTiles(float DeltaSeconds);

	/** Moves each stage of Show or Hide on, in its turn, and draws what changed. */
	void UpdateReveal(float DeltaSeconds);
	float LetterScale() const;
	FTransform Revealed(FTransform Transform, float Scale = 1.f) const;
	void ApplyBackdrops();
	void ApplyGrids();
	/** Out of every hand and out of reach; held letters go home. */
	void WithdrawLetters();

	// --- Buttons and finishing ---
	/** The buttons' places and sizes on the keyboard, from its keys. */
	void LayoutButtons();
	void BuildButtonLabels();
	/** Text laid out by HVPText in the letters' style at Scale, centred: each visible character's
	    place across, cm (-Y), and the ink's width. */
	TArray<float> LayOut(const FString& Text, float Scale, float& OutWidth);
	void UpdateFinish(float DeltaSeconds);
	void UpdateButtons(float DeltaSeconds);
	void DrawButton(FButton& Button, bool bForce);
	void PressButton(int32 Which);
	/** The finished word's letters' places across the bar (by letter), and its width. */
	void SetWord();
	/** 1 while editing, fading to 0 in the first half of finishing: keys, outlines, phantoms, DONE. */
	float KeyboardFade() const;
	/** 0 while editing, growing to 1 in the second half of finishing: BACK and OK. */
	float LargeButtonsFade() const;
	/** 0 while editing, 1 finished: how far the bar's letters are toward the word. */
	float WordAlign() const;
	void GatherTouches(TArray<TPair<int32, FVector>>& Out) const;

	float LetterReveal = 1.f;
	float BackdropReveal = 1.f;
	float GridReveal = 1.f;
	bool bWantShown = true;
	bool bRevealSettled = true;
	bool bGrabbablesLive = false;
	float AppliedBackdropReveal = -1.f;
	float AppliedGridReveal = -1.f;
	float AppliedBarWidth = -1.f;

	FName TileGroup;
	FName PhantomGroup;

	/** The keys' characters, upper case, in KeyRows order. */
	FString Keys;
	TArray<FIntPoint> KeyCells;  // per key: column, row
	TArray<float> KeyRowOffsets; // per key: its row's offset, in keys
	int32 NumRows = 0;
	float KeyboardWidth = 0.f;   // cm

	/** Every letter, by its text subsystem index. */
	TMap<int32, FTile> Tiles;
	/** Per key: the letter on it, else INDEX_NONE. */
	TArray<int32> KeyTile;
	/** Per key: seconds until it grows a new letter; negative when not waiting. */
	TArray<float> KeyRespawn;
	/** Per key: its phantom is showing. */
	TArray<bool> PhantomShown;
	/** The bar's spaces up to its last letter: the letter in each, or INDEX_NONE. */
	TArray<int32> Slots;
	/** The space a carried letter would drop into (and which letter that is), or none. */
	int32 HoverSlot = INDEX_NONE;
	int32 HoverLetter = INDEX_NONE;
	/** Where each bar letter shows: its space, or where it moves to make room for the carried letter. */
	TMap<int32, int32> ShownSlot;
	/** The spaces in use as shown: the last shown letter's (or the carried letter's) space + 1. */
	int32 ShownUsed = 0;
	float ShownBarWidth = 0.f;
	float ShownBarLeft = 0.f;
	float AppliedBarLeft = 0.f;
	/** A hand holds one of the letters (as of the last tick, or since a grab). */
	bool bAnyHeld = false;

	FButton Buttons[NumButtons];
	FName ButtonGroup;
	FName LayoutGroup;
	/** The keyboard backdrop's extent across, cm from its left edge: past the keys, if DONE needs it. */
	float KeyboardRight = 0.f;
	/** Finishing: 0 editing, 1 finished, linear in time. */
	float FinishAlpha = 0.f;
	float AppliedFinishAlpha = -1.f;
	bool bFinished = false;
	bool bConfirmed = false;
	TMap<int32, float> WordAcross;
	float WordWidth = 0.f;
	TArray<FVector> TouchPoints;
	/** Seconds the buttons have ticked, for their cooldown. */
	float ButtonClock = 0.f;

	/** The letters were last drawn at zero scale: nothing to redraw while hidden. */
	bool bLettersDrawnHidden = false;
	/** The keyboard's letters' fade they were last posed at. */
	float LastKeyboardFade = -1.f;
	/** What the letters on their keys were last posed for. */
	FTransform LastKeyboardFrame;
	float LastLetterScale = -1.f;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> LineMesh;

	/** The engine's basic shape material, tinted BackgroundColor, when BackgroundMaterial is empty. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> FallbackBackgroundMaterial;
};
