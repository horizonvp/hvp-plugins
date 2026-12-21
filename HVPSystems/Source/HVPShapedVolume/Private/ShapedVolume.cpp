#include "ShapedVolume.h"

namespace
{
	/** Below this much arc, radians, a curve is straight. */
	constexpr float MinCurve = 0.0005f;
	/** How far past its edges, as Alpha, a point still counts as inside (rounding). */
	constexpr float InsideSlack = 0.001f;

	float CurveRadians(float Degrees)
	{
		return FMath::DegreesToRadians(FMath::Clamp(Degrees, -350.f, 350.f));
	}

	/** Segment Index of Count along a way Length cm long, Gap cm apart, as Alpha. */
	void AxisRange(int32 Count, float Length, float Gap, int32 Index, float& OutMin, float& OutMax)
	{
		Count = FMath::Max(Count, 1);
		if (Length <= KINDA_SMALL_NUMBER)
		{
			OutMin = float(Index) / Count;
			OutMax = float(Index + 1) / Count;
			return;
		}
		const float GapCm = FMath::Clamp(Gap, 0.f, Length / FMath::Max(Count - 1, 1));
		const float Side = FMath::Max((Length - (Count - 1) * GapCm) / Count, 0.f);
		const float Start = Index * (Side + GapCm);
		OutMin = Start / Length;
		OutMax = (Start + Side) / Length;
	}

	/** Alpha along a straight way Length cm long for Offset cm from its middle. */
	float StraightAlpha(float Offset, float Length, bool& bInside)
	{
		if (Length <= KINDA_SMALL_NUMBER)
		{
			bInside &= FMath::Abs(Offset) <= 0.1f;
			return 0.5f;
		}
		return Offset / Length + 0.5f;
	}
}

FVector FShapedVolume::LengthsCm() const
{
	if (Shape == EShapedVolumeShape::Sphere)
	{
		// Through the shell, around its mean circle, and over it from pole to pole.
		const float Outer = FMath::Max(RadiusCm, 0.f);
		const float Inner = FMath::Clamp(InnerRadiusCm, 0.f, Outer);
		const float Mean = (Outer + Inner) * 0.5f;
		return FVector(Outer - Inner, TWO_PI * Mean, PI * Mean);
	}
	return SizeCm.ComponentMax(FVector::ZeroVector);
}

FVector FShapedVolume::LocalPoint(const FVector& Alpha) const
{
	if (Shape == EShapedVolumeShape::Sphere)
	{
		const float Outer = FMath::Max(RadiusCm, 0.f);
		const float Inner = FMath::Clamp(InnerRadiusCm, 0.f, Outer);
		const float Radius = FMath::Pow(FMath::Lerp(Inner * Inner * Inner, Outer * Outer * Outer, FMath::Clamp(float(Alpha.X), 0.f, 1.f)), 1.f / 3.f);
		const float Around = float(Alpha.Y - 0.5) * TWO_PI;  // 0.5: the front (+X); rising toward +Y
		const float CosUp = FMath::Clamp(float(Alpha.Z) * 2.f - 1.f, -1.f, 1.f);
		const float SinUp = FMath::Sqrt(1.f - CosUp * CosUp);
		return FVector(Radius * SinUp * FMath::Cos(Around), Radius * SinUp * FMath::Sin(Around), Radius * CosUp);
	}
	const FVector Size = SizeCm.ComponentMax(FVector::ZeroVector);
	const float Depth = float(Alpha.X - 0.5) * Size.X;
	const float Across = float(Alpha.Y - 0.5) * Size.Y;
	const float Up = float(Alpha.Z - 0.5) * Size.Z;
	if (Shape != EShapedVolumeShape::CurvedBox)
	{
		return FVector(Depth, Across, Up);
	}
	// The height bent first, around a horizontal axis in front (+X) of the middle; then all of it around
	// a vertical axis in front. Each arc keeps its length along the middle surface.
	float X = Depth;
	float Z = Up;
	const float Height = CurveRadians(HeightCurveDegrees);
	if (FMath::Abs(Height) > MinCurve && Size.Z > KINDA_SMALL_NUMBER)
	{
		const float Axis = Size.Z / Height;
		const float Angle = float(Alpha.Z - 0.5) * Height;
		const float Radius = Axis - Depth;
		X = Axis - Radius * FMath::Cos(Angle);
		Z = Radius * FMath::Sin(Angle);
	}
	float Y = Across;
	const float Width = CurveRadians(WidthCurveDegrees);
	if (FMath::Abs(Width) > MinCurve && Size.Y > KINDA_SMALL_NUMBER)
	{
		const float Axis = Size.Y / Width;
		const float Angle = float(Alpha.Y - 0.5) * Width;
		const float Radius = Axis - X;
		X = Axis - Radius * FMath::Cos(Angle);
		Y = Radius * FMath::Sin(Angle);
	}
	return FVector(X, Y, Z);
}

FTransform FShapedVolume::LocalFrame(const FVector& Alpha) const
{
	const FVector Point = LocalPoint(Alpha);
	FVector Out = FVector::ForwardVector;
	FVector Up = FVector::UpVector;
	if (Shape == EShapedVolumeShape::Sphere)
	{
		const float Around = float(Alpha.Y - 0.5) * TWO_PI;
		const float CosUp = FMath::Clamp(float(Alpha.Z) * 2.f - 1.f, -1.f, 1.f);
		const float SinUp = FMath::Sqrt(1.f - CosUp * CosUp);
		Out = FVector(SinUp * FMath::Cos(Around), SinUp * FMath::Sin(Around), CosUp);
		Up = FVector(-CosUp * FMath::Cos(Around), -CosUp * FMath::Sin(Around), SinUp);  // toward the top pole
	}
	else if (Shape == EShapedVolumeShape::CurvedBox)
	{
		const FVector Size = SizeCm.ComponentMax(FVector::ZeroVector);
		const float Height = CurveRadians(HeightCurveDegrees);
		const float Width = CurveRadians(WidthCurveDegrees);
		const float B = FMath::Abs(Height) > MinCurve && Size.Z > KINDA_SMALL_NUMBER ? float(Alpha.Z - 0.5) * Height : 0.f;
		const float A = FMath::Abs(Width) > MinCurve && Size.Y > KINDA_SMALL_NUMBER ? float(Alpha.Y - 0.5) * Width : 0.f;
		const FVector Flat(FMath::Cos(A), -FMath::Sin(A), 0.f);  // which way +X turns, bent across
		Out = Flat * FMath::Cos(B) - FVector::UpVector * FMath::Sin(B);
		Up = Flat * FMath::Sin(B) + FVector::UpVector * FMath::Cos(B);
	}
	return FTransform(FRotationMatrix::MakeFromXZ(Out, Up).ToQuat(), Point);
}

bool FShapedVolume::LocalToAlpha(const FVector& Local, FVector& OutAlpha) const
{
	bool bInside = true;
	if (Shape == EShapedVolumeShape::Sphere)
	{
		const float Outer = FMath::Max(RadiusCm, 0.f);
		const float Inner = FMath::Clamp(InnerRadiusCm, 0.f, Outer);
		const float Radius = float(Local.Size());
		const float Span = Outer * Outer * Outer - Inner * Inner * Inner;
		OutAlpha.X = Span > KINDA_SMALL_NUMBER ? (Radius * Radius * Radius - Inner * Inner * Inner) / Span : 0.5f;
		OutAlpha.Y = FMath::Atan2(float(Local.Y), float(Local.X)) / TWO_PI + 0.5f;
		OutAlpha.Z = Radius > KINDA_SMALL_NUMBER ? (float(Local.Z) / Radius + 1.f) * 0.5f : 0.5f;
		return Radius <= Outer + 0.01f && Radius >= Inner - 0.01f;
	}
	const FVector Size = SizeCm.ComponentMax(FVector::ZeroVector);
	float X = float(Local.X);
	float Y = float(Local.Y);
	float Z = float(Local.Z);
	float AlphaY = 0.f;
	float AlphaZ = 0.f;
	bool bWidthCurved = false;
	bool bHeightCurved = false;
	if (Shape == EShapedVolumeShape::CurvedBox)
	{
		// LocalPoint backward: unbend the width, then the height.
		const float Width = CurveRadians(WidthCurveDegrees);
		if (FMath::Abs(Width) > MinCurve && Size.Y > KINDA_SMALL_NUMBER)
		{
			const float Axis = Size.Y / Width;
			const float Sign = FMath::Sign(Axis);
			const float ToAxis = Axis - X;
			const float Radius = Sign * FMath::Sqrt(ToAxis * ToAxis + Y * Y);
			const float Angle = FMath::Atan2(Y * Sign, ToAxis * Sign);
			X = Axis - Radius;
			AlphaY = Angle / Width + 0.5f;
			bWidthCurved = true;
		}
		const float Height = CurveRadians(HeightCurveDegrees);
		if (FMath::Abs(Height) > MinCurve && Size.Z > KINDA_SMALL_NUMBER)
		{
			const float Axis = Size.Z / Height;
			const float Sign = FMath::Sign(Axis);
			const float ToAxis = Axis - X;
			const float Radius = Sign * FMath::Sqrt(ToAxis * ToAxis + Z * Z);
			const float Angle = FMath::Atan2(Z * Sign, ToAxis * Sign);
			X = Axis - Radius;
			AlphaZ = Angle / Height + 0.5f;
			bHeightCurved = true;
		}
	}
	OutAlpha.X = StraightAlpha(X, Size.X, bInside);
	OutAlpha.Y = bWidthCurved ? AlphaY : StraightAlpha(Y, Size.Y, bInside);
	OutAlpha.Z = bHeightCurved ? AlphaZ : StraightAlpha(Z, Size.Z, bInside);
	for (int32 Way = 0; Way < 3; ++Way)
	{
		bInside &= OutAlpha[Way] >= -InsideSlack && OutAlpha[Way] <= 1.f + InsideSlack;
	}
	return bInside;
}

FVector FShapedVolume::LocalCentre() const
{
	return Shape == EShapedVolumeShape::Sphere ? FVector::ZeroVector : LocalPoint(FVector(0.5f));
}

FBox FShapedVolume::LocalBounds() const
{
	if (Shape == EShapedVolumeShape::Sphere)
	{
		return FBox(FVector(-RadiusCm), FVector(RadiusCm));
	}
	// Its outside, sampled: the curves bulge between corners.
	FBox Box(ForceInit);
	constexpr int32 Steps = 16;
	for (int32 I = 0; I <= Steps; ++I)
	{
		for (int32 J = 0; J <= Steps; ++J)
		{
			const float A = float(I) / Steps;
			const float B = float(J) / Steps;
			for (const float Side : { 0.f, 1.f })
			{
				Box += LocalPoint(FVector(Side, A, B));
				Box += LocalPoint(FVector(A, Side, B));
				Box += LocalPoint(FVector(A, B, Side));
			}
		}
	}
	return Box;
}

FIntVector FShapedVolume::SegmentCounts() const
{
	if (!CanSegment())
	{
		return FIntVector(1, 1, 1);
	}
	return FIntVector(FMath::Clamp(Segments.X, 1, 64), FMath::Clamp(Segments.Y, 1, 64), FMath::Clamp(Segments.Z, 1, 64));
}

int32 FShapedVolume::NumSegments() const
{
	const FIntVector Counts = SegmentCounts();
	return Counts.X * Counts.Y * Counts.Z;
}

FIntVector FShapedVolume::SegmentCell(int32 Index) const
{
	const FIntVector Counts = SegmentCounts();
	if (Index < 0 || Index >= Counts.X * Counts.Y * Counts.Z)
	{
		return FIntVector(INDEX_NONE);
	}
	// Reading order from the front: layers front to back, rows top to bottom, columns left (+Y) to right.
	const int32 PerLayer = Counts.Y * Counts.Z;
	const int32 Layer = Index / PerLayer;
	const int32 Row = (Index % PerLayer) / Counts.Y;
	const int32 Column = Index % Counts.Y;
	return FIntVector(Counts.X - 1 - Layer, Counts.Y - 1 - Column, Counts.Z - 1 - Row);
}

int32 FShapedVolume::SegmentIndex(const FIntVector& Cell) const
{
	const FIntVector Counts = SegmentCounts();
	if (Cell.X < 0 || Cell.Y < 0 || Cell.Z < 0 || Cell.X >= Counts.X || Cell.Y >= Counts.Y || Cell.Z >= Counts.Z)
	{
		return INDEX_NONE;
	}
	const int32 Layer = Counts.X - 1 - Cell.X;
	const int32 Row = Counts.Z - 1 - Cell.Z;
	const int32 Column = Counts.Y - 1 - Cell.Y;
	return Layer * Counts.Y * Counts.Z + Row * Counts.Y + Column;
}

void FShapedVolume::SegmentBounds(int32 Index, FVector& OutMin, FVector& OutMax) const
{
	OutMin = FVector::ZeroVector;
	OutMax = FVector::OneVector;
	const FIntVector Cell = SegmentCell(Index);
	if (Cell.X == INDEX_NONE || NumSegments() <= 1)
	{
		return;
	}
	const FIntVector Counts = SegmentCounts();
	const FVector Lengths = LengthsCm();
	for (int32 Way = 0; Way < 3; ++Way)
	{
		float Min, Max;
		AxisRange(Counts[Way], float(Lengths[Way]), float(SegmentGapCm[Way]), Cell[Way], Min, Max);
		OutMin[Way] = Min;
		OutMax[Way] = Max;
	}
}

FVector FShapedVolume::SegmentAlpha(int32 Index, const FVector& AlphaInSegment) const
{
	FVector Min, Max;
	SegmentBounds(Index, Min, Max);
	return Min + (Max - Min) * AlphaInSegment;
}

int32 FShapedVolume::SegmentAt(const FVector& Alpha) const
{
	const FIntVector Counts = SegmentCounts();
	const FVector Lengths = LengthsCm();
	FIntVector Cell;
	for (int32 Way = 0; Way < 3; ++Way)
	{
		Cell[Way] = INDEX_NONE;
		for (int32 Index = 0; Index < Counts[Way]; ++Index)
		{
			float Min, Max;
			AxisRange(Counts[Way], float(Lengths[Way]), float(SegmentGapCm[Way]), Index, Min, Max);
			if (Alpha[Way] >= Min - InsideSlack && Alpha[Way] <= Max + InsideSlack)
			{
				Cell[Way] = Index;
				break;
			}
		}
		if (Cell[Way] == INDEX_NONE)
		{
			return INDEX_NONE;
		}
	}
	return SegmentIndex(Cell);
}

FVector FShapedVolume::RandomAlpha(FRandomStream& Stream, int32 Segment) const
{
	FVector Min, Max;
	SegmentBounds(Segment, Min, Max);
	const FVector Random(Stream.FRand(), Stream.FRand(), Stream.FRand());
	return Min + (Max - Min) * Random;
}

void FShapedVolume::ScatterAlphas(int32 Count, FRandomStream& Stream, TArray<FVector>& OutAlphas, float Jitter, int32 Segment) const
{
	OutAlphas.Reset();
	if (Count <= 0)
	{
		return;
	}
	OutAlphas.Reserve(Count);
	FVector Min, Max;
	SegmentBounds(Segment, Min, Max);
	const FVector Lengths = LengthsCm() * (Max - Min);

	// Cells each way in proportion to its length (a flat or thin way gets one), with about 15% to spare.
	FIntVector Cells(1, 1, 1);
	int32 Ways = 0;
	double Product = 1.0;
	for (int32 Way = 0; Way < 3; ++Way)
	{
		if (Lengths[Way] > 0.01)
		{
			++Ways;
			Product *= Lengths[Way];
		}
	}
	if (Ways > 0)
	{
		const double PerCm = FMath::Pow(Count * 1.15 / Product, 1.0 / Ways);
		for (int32 Way = 0; Way < 3; ++Way)
		{
			if (Lengths[Way] > 0.01)
			{
				Cells[Way] = FMath::Max(1, FMath::RoundToInt(Lengths[Way] * PerCm));
			}
		}
	}
	while (int64(Cells.X) * Cells.Y * Cells.Z < Count)
	{
		// Too few after rounding: add a row the way whose cells are longest.
		int32 Longest = 0;
		double Most = -1.0;
		for (int32 Way = 0; Way < 3; ++Way)
		{
			const double Cell = Lengths[Way] > 0.01 ? Lengths[Way] / Cells[Way] : (Ways == 0 && Way == 0 ? 1.0 : -1.0);
			if (Cell > Most)
			{
				Most = Cell;
				Longest = Way;
			}
		}
		++Cells[Longest];
	}

	// Count of the cells at random, each point jittered within its cell.
	const int32 Total = Cells.X * Cells.Y * Cells.Z;
	TArray<int32> Order;
	Order.SetNumUninitialized(Total);
	for (int32 Index = 0; Index < Total; ++Index)
	{
		Order[Index] = Index;
	}
	for (int32 Index = Total - 1; Index > 0; --Index)
	{
		Order.Swap(Index, Stream.RandRange(0, Index));
	}
	const float Spread = FMath::Clamp(Jitter, 0.f, 1.f);
	for (int32 Point = 0; Point < Count; ++Point)
	{
		const int32 Cell = Order[Point];
		const FIntVector At(Cell % Cells.X, (Cell / Cells.X) % Cells.Y, Cell / (Cells.X * Cells.Y));
		FVector Alpha;
		for (int32 Way = 0; Way < 3; ++Way)
		{
			const float InCell = 0.5f + (Stream.FRand() - 0.5f) * Spread;
			Alpha[Way] = Min[Way] + (Max[Way] - Min[Way]) * (At[Way] + InCell) / Cells[Way];
		}
		OutAlphas.Add(Alpha);
	}
}
