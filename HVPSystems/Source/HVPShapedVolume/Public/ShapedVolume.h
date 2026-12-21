#pragma once

#include "CoreMinimal.h"
#include "ShapedVolume.generated.h"

/** A Shaped Volume's shape. */
UENUM(BlueprintType)
enum class EShapedVolumeShape : uint8
{
	/** A box: Size Cm deep (X), wide (Y) and high (Z), centred on the origin. */
	Box,
	/** A box bent around the vertical axis (its width), the horizontal (its height), or both: a curved
	    screen, a band, a dome section. Width and height run along the curves. */
	CurvedBox UMETA(DisplayName = "Curved Box"),
	/** A sphere, solid or a shell (Inner Radius Cm). */
	Sphere,
};

/**
 * A volume's shape, its segments, and the maths for laying things out in it, in its own space
 * (centred on the origin; the front faces +X). Pure data: it holds nothing about what's put there.
 *
 * Points are given by Alpha, 0 to 1 along each of the volume's three ways:
 * - Box, Curved Box: X back (0) to front (1), Y right (0, -Y) to left (1, +Y) as seen from the front,
 *   Z bottom (0) to top (1). On a Curved Box, Y and Z run along its curves.
 * - Sphere: X the radius (0 inner to 1 outer, evenly by volume), Y around the vertical axis, Z bottom
 *   to top (evenly by area). Equal steps of Alpha are equal amounts of the sphere.
 *
 * Segments (Box, Curved Box) split it into a grid of regions, Segments per way, Segment Gap Cm apart.
 * They're numbered in reading order as seen from the front: the top row first, each left to right,
 * then the next row down; front layer first.
 */
USTRUCT(BlueprintType)
struct HVPSHAPEDVOLUME_API FShapedVolume
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume")
	EShapedVolumeShape Shape = EShapedVolumeShape::Box;

	/** Deep (X), wide (Y) and high (Z), cm. A Curved Box's width and height are along its curves. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume",
		meta = (EditCondition = "Shape != EShapedVolumeShape::Sphere", EditConditionHides, ClampMin = "0"))
	FVector SizeCm = FVector(20.f, 100.f, 50.f);

	/** Curved Box: its width bent around a vertical axis by this much arc. Positive curves its sides
	    toward the front (+X), like a curved screen; negative, away; 0 straight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume",
		meta = (EditCondition = "Shape == EShapedVolumeShape::CurvedBox", EditConditionHides, ClampMin = "-350", ClampMax = "350", Units = "deg"))
	float WidthCurveDegrees = 30.f;

	/** Curved Box: its height bent around a horizontal axis by this much arc. Positive curves its top and
	    bottom toward the front; negative, away; 0 straight. Both curves together make a dome section. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume",
		meta = (EditCondition = "Shape == EShapedVolumeShape::CurvedBox", EditConditionHides, ClampMin = "-350", ClampMax = "350", Units = "deg"))
	float HeightCurveDegrees = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume",
		meta = (EditCondition = "Shape == EShapedVolumeShape::Sphere", EditConditionHides, ClampMin = "0", Units = "cm"))
	float RadiusCm = 50.f;

	/** Sphere: hollow inside this radius (a shell). 0: solid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume",
		meta = (EditCondition = "Shape == EShapedVolumeShape::Sphere", EditConditionHides, ClampMin = "0", Units = "cm"))
	float InnerRadiusCm = 0.f;

	/** Box, Curved Box: regions along its depth (X), width (Y) and height (Z). 1, 1, 1: unsegmented. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume|Segments",
		meta = (EditCondition = "Shape != EShapedVolumeShape::Sphere", EditConditionHides, ClampMin = "1", ClampMax = "64"))
	FIntVector Segments = FIntVector(1, 1, 1);

	/** Between neighbouring regions along each way, cm (along the curves). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shaped Volume|Segments",
		meta = (EditCondition = "Shape != EShapedVolumeShape::Sphere", EditConditionHides, ClampMin = "0"))
	FVector SegmentGapCm = FVector::ZeroVector;

	// --- Points ---

	/** The point at Alpha (0-1 each way), in the volume's space. */
	FVector LocalPoint(const FVector& Alpha) const;
	/** The point at Alpha, turned to the volume there: X out of its front (Sphere: outward), Z up along it. */
	FTransform LocalFrame(const FVector& Alpha) const;
	/** Where Local is as Alpha. True if it's inside the volume (Alpha then 0-1 each way). */
	bool LocalToAlpha(const FVector& Local, FVector& OutAlpha) const;
	/** The middle: Alpha 0.5 each way (a Sphere's centre). */
	FVector LocalCentre() const;
	/** Bounds of the volume, in its space. */
	FBox LocalBounds() const;
	/** How long each way of Alpha is, cm (at the middle surface, for a Curved Box). */
	FVector LengthsCm() const;

	// --- Segments ---

	bool CanSegment() const { return Shape != EShapedVolumeShape::Sphere; }
	/** Segments each way: 1, 1, 1 for a Sphere. */
	FIntVector SegmentCounts() const;
	int32 NumSegments() const;
	/** Segment Index's place in the grid: its layer (X), column (Y) and row (Z), counted as Alpha runs
	    (from the back, the right, the bottom). INDEX_NONE each way if there's no such segment. */
	FIntVector SegmentCell(int32 Index) const;
	/** The segment at Cell (as SegmentCell gives it), in reading order. */
	int32 SegmentIndex(const FIntVector& Cell) const;
	/** Segment Index's extent as Alpha. Without segments (or Index out of range), the whole volume. */
	void SegmentBounds(int32 Index, FVector& OutMin, FVector& OutMax) const;
	/** Alpha within segment Index (0-1 each way across it) as Alpha in the volume. */
	FVector SegmentAlpha(int32 Index, const FVector& AlphaInSegment) const;
	/** The segment Alpha is in; INDEX_NONE in a gap or outside. */
	int32 SegmentAt(const FVector& Alpha) const;

	// --- Many points ---

	/** A random point's Alpha, spread evenly through the volume (or segment Segment). */
	FVector RandomAlpha(FRandomStream& Stream, int32 Segment = INDEX_NONE) const;
	/** Count points spread evenly through the volume (or segment Segment), as Alpha: a jittered grid, with
	    some cells to spare drawn at random, so they're even, irregular and none close together. Jitter 0
	    puts each at its cell's middle; 1, anywhere in it. */
	void ScatterAlphas(int32 Count, FRandomStream& Stream, TArray<FVector>& OutAlphas, float Jitter = 0.5f, int32 Segment = INDEX_NONE) const;
};
