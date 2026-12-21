#include "ShapedVolume.h"
#include "ShapedVolumeComponent.h"

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace ShapedVolumeTest
{
	/** Every Alpha back through LocalPoint and LocalToAlpha lands where it started, inside. */
	bool RoundTrips(const FShapedVolume& Volume, FString& OutWorst)
	{
		FRandomStream Stream(7);
		double Worst = 0.0;
		bool bAllInside = true;
		for (int32 Index = 0; Index < 300; ++Index)
		{
			const FVector Alpha(Stream.FRand(), Stream.FRand(), Stream.FRand());
			FVector Back;
			bAllInside &= Volume.LocalToAlpha(Volume.LocalPoint(Alpha), Back);
			// Compare where they are: a flat way's Alpha comes back as 0.5.
			Worst = FMath::Max(Worst, FVector::Dist(Volume.LocalPoint(Back), Volume.LocalPoint(Alpha)));
		}
		OutWorst = FString::Printf(TEXT("%.4f cm"), Worst);
		return bAllInside && Worst < 0.01;
	}

	/** Length of the line through Alpha space from A to B, measured in the volume. */
	double PathCm(const FShapedVolume& Volume, const FVector& A, const FVector& B)
	{
		double Length = 0.0;
		constexpr int32 Steps = 400;
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			Length += FVector::Dist(Volume.LocalPoint(FMath::Lerp(A, B, double(Step) / Steps)), Volume.LocalPoint(FMath::Lerp(A, B, double(Step + 1) / Steps)));
		}
		return Length;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapedVolumeShapesTest, "HVP.ShapedVolume.Shapes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShapedVolumeShapesTest::RunTest(const FString& Parameters)
{
	using namespace ShapedVolumeTest;
	FString Worst;

	// Box: Alpha straight across Size Cm, centred.
	FShapedVolume Box;
	Box.SizeCm = FVector(20.f, 100.f, 40.f);
	TestTrue(TEXT("Box: the middle at the origin"), Box.LocalPoint(FVector(0.5f)).Equals(FVector::ZeroVector, 0.001));
	TestTrue(TEXT("Box: front, left, top corner"), Box.LocalPoint(FVector::OneVector).Equals(FVector(10.f, 50.f, 20.f), 0.001));
	TestTrue(TEXT("Box: round trips"), RoundTrips(Box, Worst));
	FVector Alpha;
	TestFalse(TEXT("Box: outside is outside"), Box.LocalToAlpha(FVector(0.f, 60.f, 0.f), Alpha));

	// Curved Box, width bent toward the front: its sides come forward, each arc keeps its length.
	FShapedVolume Curved = Box;
	Curved.Shape = EShapedVolumeShape::CurvedBox;
	Curved.WidthCurveDegrees = 90.f;
	const FVector Side = Curved.LocalPoint(FVector(0.5f, 1.f, 0.5f));
	TestTrue(TEXT("Curved: the middle stays put"), Curved.LocalPoint(FVector(0.5f)).Equals(FVector::ZeroVector, 0.001));
	TestTrue(TEXT("Curved: the left side curves to the front"), Side.X > 10.f && Side.Y > 0.f && Side.Y < 50.f);
	TestEqual(TEXT("Curved: the width is the arc's length"), PathCm(Curved, FVector(0.5f, 0.f, 0.5f), FVector(0.5f, 1.f, 0.5f)), 100.0, 0.05);
	TestEqual(TEXT("Curved: depth through it"), FVector::Dist(Curved.LocalPoint(FVector(0.f, 1.f, 0.5f)), Curved.LocalPoint(FVector(1.f, 1.f, 0.5f))), 20.0, 0.001);
	TestTrue(TEXT("Curved: round trips"), RoundTrips(Curved, Worst));
	AddInfo(TEXT("Curved width round trip, worst ") + Worst);
	Curved.WidthCurveDegrees = -90.f;
	TestTrue(TEXT("Curved the other way: the sides go back"), Curved.LocalPoint(FVector(0.5f, 1.f, 0.5f)).X < -10.f);
	TestTrue(TEXT("...round trips"), RoundTrips(Curved, Worst));

	// Both curves: a dome section. Each arc still its length; the corners come forward most.
	Curved.WidthCurveDegrees = 60.f;
	Curved.HeightCurveDegrees = 45.f;
	TestEqual(TEXT("Dome: the height is the arc's length"), PathCm(Curved, FVector(0.5f, 0.5f, 0.f), FVector(0.5f, 0.5f, 1.f)), 40.0, 0.05);
	TestTrue(TEXT("Dome: the top comes forward"), Curved.LocalPoint(FVector(0.5f, 0.5f, 1.f)).X > 0.5f);
	TestTrue(TEXT("Dome: round trips"), RoundTrips(Curved, Worst));
	AddInfo(TEXT("Dome round trip, worst ") + Worst);

	// Its frame: X out of its front (along rising depth), Z up along it.
	bool bFrames = true;
	FRandomStream Stream(3);
	for (int32 Index = 0; Index < 50; ++Index)
	{
		const FVector At(Stream.FRand(), Stream.FRand(), Stream.FRand());
		const FTransform Frame = Curved.LocalFrame(At);
		const FVector Out = (Curved.LocalPoint(At + FVector(0.01f, 0.f, 0.f)) - Curved.LocalPoint(At)).GetSafeNormal();
		const FVector Up = (Curved.LocalPoint(At + FVector(0.f, 0.f, 0.01f)) - Curved.LocalPoint(At)).GetSafeNormal();
		bFrames &= Frame.GetLocation().Equals(Curved.LocalPoint(At), 0.001);
		bFrames &= FVector::DotProduct(Frame.GetUnitAxis(EAxis::X), Out) > 0.999;
		bFrames &= FVector::DotProduct(Frame.GetUnitAxis(EAxis::Z), Up) > 0.99;
	}
	TestTrue(TEXT("Frames: out of the front, up along it"), bFrames);

	// Sphere, a shell: every point between the radii, outward-facing frames, round trips.
	FShapedVolume Sphere;
	Sphere.Shape = EShapedVolumeShape::Sphere;
	Sphere.RadiusCm = 50.f;
	Sphere.InnerRadiusCm = 30.f;
	bool bInShell = true;
	bool bOutward = true;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		const FVector At(Stream.FRand(), Stream.FRand(), Stream.FRand());
		const FVector Point = Sphere.LocalPoint(At);
		bInShell &= Point.Size() >= 29.99 && Point.Size() <= 50.01;
		bOutward &= FVector::DotProduct(Sphere.LocalFrame(At).GetUnitAxis(EAxis::X), Point.GetSafeNormal()) > 0.999;
	}
	TestTrue(TEXT("Sphere: within the shell"), bInShell);
	TestTrue(TEXT("Sphere: frames face outward"), bOutward);
	TestTrue(TEXT("Sphere: round trips"), RoundTrips(Sphere, Worst));
	TestFalse(TEXT("Sphere: the hollow is outside"), Sphere.LocalToAlpha(FVector(10.f, 0.f, 0.f), Alpha));
	TestEqual(TEXT("Sphere: no segments"), Sphere.NumSegments(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapedVolumeSegmentsTest, "HVP.ShapedVolume.Segments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShapedVolumeSegmentsTest::RunTest(const FString& Parameters)
{
	// 4 across, 2 up, 6 cm apart on a curved box 106 x 50: squares of 22 cm.
	FShapedVolume Volume;
	Volume.Shape = EShapedVolumeShape::CurvedBox;
	Volume.SizeCm = FVector(12.f, 106.f, 50.f);
	Volume.WidthCurveDegrees = 15.f;
	Volume.Segments = FIntVector(1, 4, 2);
	Volume.SegmentGapCm = FVector(0.f, 6.f, 6.f);
	TestEqual(TEXT("Eight segments"), Volume.NumSegments(), 8);

	// Reading order from the front: the top row left (+Y) to right, then the bottom.
	FVector Min, Max;
	Volume.SegmentBounds(0, Min, Max);
	TestTrue(TEXT("0: top left"), FMath::IsNearlyEqual(Max.Y, 1.0, 0.0001) && FMath::IsNearlyEqual(Max.Z, 1.0, 0.0001));
	TestEqual(TEXT("...22 cm across"), (Max.Y - Min.Y) * 106.0, 22.0, 0.001);
	TestEqual(TEXT("...22 cm up"), (Max.Z - Min.Z) * 50.0, 22.0, 0.001);
	FVector NextMin, NextMax;
	Volume.SegmentBounds(1, NextMin, NextMax);
	TestEqual(TEXT("1: next to its right, 6 cm on"), (Min.Y - NextMax.Y) * 106.0, 6.0, 0.001);
	Volume.SegmentBounds(3, Min, Max);
	TestTrue(TEXT("3: top right"), FMath::IsNearlyEqual(Min.Y, 0.0, 0.0001) && FMath::IsNearlyEqual(Max.Z, 1.0, 0.0001));
	Volume.SegmentBounds(4, Min, Max);
	TestTrue(TEXT("4: bottom left"), FMath::IsNearlyEqual(Max.Y, 1.0, 0.0001) && FMath::IsNearlyEqual(Min.Z, 0.0, 0.0001));

	bool bFound = true;
	for (int32 Segment = 0; Segment < 8; ++Segment)
	{
		bFound &= Volume.SegmentAt(Volume.SegmentAlpha(Segment, FVector(0.5f))) == Segment;
		bFound &= Volume.SegmentIndex(Volume.SegmentCell(Segment)) == Segment;
	}
	TestTrue(TEXT("Each segment's middle is in it"), bFound);
	TestEqual(TEXT("A gap is in none"), Volume.SegmentAt(FVector(0.5f, 0.5f, 0.5f)), int32(INDEX_NONE));

	// Scattering: all in the volume or the segment, evenly (none close together).
	FRandomStream Stream(11);
	TArray<FVector> Alphas;
	Volume.ScatterAlphas(60, Stream, Alphas);
	TestEqual(TEXT("Sixty points"), Alphas.Num(), 60);
	auto Closest = [](const FShapedVolume& In, const TArray<FVector>& Points)
	{
		double Nearest = TNumericLimits<double>::Max();
		for (int32 A = 0; A < Points.Num(); ++A)
		{
			for (int32 B = A + 1; B < Points.Num(); ++B)
			{
				Nearest = FMath::Min(Nearest, FVector::Dist(In.LocalPoint(Points[A]), In.LocalPoint(Points[B])));
			}
		}
		return Nearest;
	};
	bool bInside = true;
	for (const FVector& At : Alphas)
	{
		FVector Back;
		bInside &= Volume.LocalToAlpha(Volume.LocalPoint(At), Back);
	}
	TestTrue(TEXT("...all inside"), bInside);
	// 60 over 106 x 50 x 12 cm: about 8 cm apart on average.
	const double Nearest = Closest(Volume, Alphas);
	TestTrue(TEXT("...none close together"), Nearest > 2.0);
	Volume.ScatterAlphas(12, Stream, Alphas, 0.5f, 5);
	bool bInSegment = true;
	for (const FVector& At : Alphas)
	{
		bInSegment &= Volume.SegmentAt(At) == 5;
	}
	TestTrue(TEXT("Twelve in segment 5, all in it"), Alphas.Num() == 12 && bInSegment);
	AddInfo(FString::Printf(TEXT("60 scattered: nearest two %.1f cm apart"), Nearest));

	// Flat (no depth): even over its face.
	FShapedVolume Flat;
	Flat.SizeCm = FVector(0.f, 100.f, 100.f);
	Flat.ScatterAlphas(100, Stream, Alphas, 0.5f);
	bool bOnFace = true;
	for (const FVector& At : Alphas)
	{
		bOnFace &= FMath::IsNearlyEqual(At.X, 0.5, 0.0001) || Flat.LocalPoint(At).X == 0.0;
	}
	TestTrue(TEXT("Flat: on its face"), bOnFace);
	// 100 over 100 x 100 cm: 9 cm cells, each point at most a quarter cell off its middle.
	const double FlatNearest = Closest(Flat, Alphas);
	TestTrue(TEXT("Flat: spread (none within 4 cm)"), FlatNearest > 4.0);
	AddInfo(FString::Printf(TEXT("100 on a 1 m square: nearest two %.1f cm apart"), FlatNearest));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapedVolumeComponentTest, "HVP.ShapedVolume.Component",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShapedVolumeComponentTest::RunTest(const FString& Parameters)
{
	UShapedVolumeComponent* Component = NewObject<UShapedVolumeComponent>(GetTransientPackage());
	FShapedVolume Volume;
	Volume.Shape = EShapedVolumeShape::CurvedBox;
	Volume.SizeCm = FVector(10.f, 120.f, 60.f);
	Volume.WidthCurveDegrees = 25.f;
	Volume.Segments = FIntVector(1, 3, 2);
	Volume.SegmentGapCm = FVector(0.f, 4.f, 4.f);
	Component->SetVolume(Volume);
	const FTransform Placed(FRotator(10.f, 140.f, 0.f), FVector(100.f, -40.f, 150.f), FVector(1.f));
	Component->SetWorldTransform(Placed);

	// World space: the volume moves and turns with the component.
	const FVector Alpha(0.2f, 0.9f, 0.7f);
	TestTrue(TEXT("Points in the world"), Component->GetPoint(Alpha).Equals(Placed.TransformPosition(Volume.LocalPoint(Alpha)), 0.001));
	FVector Back;
	TestTrue(TEXT("...and back"), Component->GetAlphaOf(Component->GetPoint(Alpha), Back) && Back.Equals(Alpha, 0.0001));
	TestTrue(TEXT("Frames turned with it"), FVector::DotProduct(Component->GetFrame(FVector(0.5f)).GetUnitAxis(EAxis::X), Placed.GetUnitAxis(EAxis::X)) > 0.9999);

	bool bSegments = true;
	for (int32 Segment = 0; Segment < Component->GetSegmentCount(); ++Segment)
	{
		bSegments &= Component->GetSegmentAt(Component->GetSegmentCentre(Segment)) == Segment;
	}
	TestTrue(TEXT("Six segments, each found where it is"), Component->GetSegmentCount() == 6 && bSegments);

	const TArray<FVector> Points = Component->ScatterPoints(40, 5);
	bool bInside = true;
	for (const FVector& Point : Points)
	{
		bInside &= Component->IsPointInside(Point);
	}
	TestTrue(TEXT("Forty scattered, all inside"), Points.Num() == 40 && bInside);
	TestTrue(TEXT("The same seed, the same points"), Component->ScatterPoints(40, 5) == Points);
	const TArray<FVector> InSegment = Component->ScatterPoints(8, 5, 0.5f, 4);
	bool bInFour = InSegment.Num() == 8;
	for (const FVector& Point : InSegment)
	{
		bInFour &= Component->GetSegmentAt(Point) == 4;
	}
	TestTrue(TEXT("Eight in segment 4"), bInFour);
	FRandomStream Stream(2);
	TestEqual(TEXT("A random point in segment 2"), Component->GetSegmentAt(Component->GetRandomPoint(Stream, 2)), 2);
	TestFalse(TEXT("Far away is outside"), Component->IsPointInside(FVector(5000.f)));
	return true;
}

#endif
