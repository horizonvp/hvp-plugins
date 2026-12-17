#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "ShapedVolume.h"
#include "ShapedVolumeComponent.generated.h"

/** How a Shaped Volume's outline is drawn. */
USTRUCT(BlueprintType)
struct HVPSHAPEDVOLUME_API FShapedVolumeDebug
{
	GENERATED_BODY()

	/** Draw the volume's outline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume Debug")
	bool bShowOutline = true;

	/** Draw each segment's outline too. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume Debug")
	bool bShowSegments = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume Debug")
	FLinearColor OutlineColor = FLinearColor(0.15f, 0.65f, 1.f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume Debug")
	FLinearColor SegmentColor = FLinearColor(1.f, 0.6f, 0.15f);

	/** Lines this thick, cm (0: one pixel). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume Debug", meta = (ClampMin = "0", ClampMax = "5"))
	float Thickness = 0.f;

	/** Draw it while playing too (it's always drawn in the editor's viewports). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume Debug")
	bool bShowInGame = false;
};

/**
 * A Shaped Volume: an editable zone (box, curved box or sphere, optionally split into segments) that an
 * actor lays things out in. It is pure layout: it answers where points are (one at a given Alpha, at
 * random, or many scattered evenly, in the whole volume or a segment) and keeps nothing about what the
 * actor puts there. All its Blueprint functions work in world space; Volume's own functions work in the
 * component's space.
 *
 * Its outline is drawn in the editor (Debug). Moving, turning or scaling the component moves the volume.
 */
UCLASS(ClassGroup = (HVP), meta = (BlueprintSpawnableComponent, DisplayName = "Shaped Volume"),
	hidecategories = (Object, LOD, Lighting, TextureStreaming, Collision, Physics, Activation, Cooking, Rendering, Navigation, HLOD, Mobile, RayTracing, AssetUserData, Tags))
class HVPSHAPEDVOLUME_API UShapedVolumeComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UShapedVolumeComponent();

	// --- Debug ---

	/** How the outline is drawn. Set by the owning actor if it drives its volumes' debug settings. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shaped Volume Debug", meta = (ShowOnlyInnerProperties, EditCondition = "!bDebugSetByOwner"))
	FShapedVolumeDebug Debug;

	/** The owner sets Debug (its own settings up top): edit them there. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Shaped Volume Debug")
	bool bDebugSetByOwner = false;

	/** Sets how the outline is drawn. */
	UFUNCTION(BlueprintCallable, Category = "Shaped Volume|Debug")
	void SetDebug(const FShapedVolumeDebug& InDebug);

	// --- The volume ---

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shaped Volume", meta = (ShowOnlyInnerProperties))
	FShapedVolume Volume;

	/** Sets the volume's shape and segments. */
	UFUNCTION(BlueprintCallable, Category = "Shaped Volume")
	void SetVolume(const FShapedVolume& InVolume);

	UFUNCTION(BlueprintPure, Category = "Shaped Volume")
	FShapedVolume GetVolume() const { return Volume; }

	// --- Points (world space) ---

	/** The point at Alpha: 0-1 along each of the volume's ways (see Shaped Volume). */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume")
	FVector GetPoint(FVector Alpha) const;

	/** The point at Alpha, turned to the volume there: X out of its front (a sphere: outward), Z up along
	    it. Things that should face out of the volume can take its rotation. */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume")
	FTransform GetFrame(FVector Alpha) const;

	/** The volume's middle. */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume")
	FVector GetCentre() const;

	/** A random point in the volume (or in segment Segment, if 0 or more). */
	UFUNCTION(BlueprintCallable, Category = "Shaped Volume")
	FVector GetRandomPoint(UPARAM(ref) FRandomStream& Stream, int32 Segment = -1) const;

	/** Count points spread evenly through the volume (or segment Segment, if 0 or more): irregular, none
	    close together. Seed 0: different each time. Jitter 0 lines them up on a grid; 1 is the most
	    irregular. */
	UFUNCTION(BlueprintCallable, Category = "Shaped Volume")
	TArray<FVector> ScatterPoints(int32 Count, int32 Seed = 0, float Jitter = 0.5f, int32 Segment = -1) const;

	/** As Scatter Points, each turned to the volume where it is (as Get Frame). */
	UFUNCTION(BlueprintCallable, Category = "Shaped Volume")
	TArray<FTransform> ScatterFrames(int32 Count, int32 Seed = 0, float Jitter = 0.5f, int32 Segment = -1) const;

	/** Where World is in the volume, as Alpha. True if it's inside. */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume")
	bool GetAlphaOf(FVector World, FVector& Alpha) const;

	UFUNCTION(BlueprintPure, Category = "Shaped Volume")
	bool IsPointInside(FVector World) const;

	// --- Segments (world space) ---

	/** How many segments (1 without segmenting; a sphere has none). Numbered in reading order as seen from
	    the volume's front: the top row first, each left to right, then the next row down; front layer
	    first. */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume|Segments")
	int32 GetSegmentCount() const { return Volume.NumSegments(); }

	/** The point at Alpha across segment Segment (0-1 each way across it). */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume|Segments")
	FVector GetPointInSegment(int32 Segment, FVector Alpha) const;

	UFUNCTION(BlueprintPure, Category = "Shaped Volume|Segments")
	FVector GetSegmentCentre(int32 Segment) const;

	/** The segment World is in: -1 outside the volume or in a gap between segments. */
	UFUNCTION(BlueprintPure, Category = "Shaped Volume|Segments")
	int32 GetSegmentAt(FVector World) const;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual void OnRegister() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void Refresh();
};
