#include "ShapedVolumeComponent.h"

#include "PrimitiveSceneProxy.h"
#include "SceneManagement.h"

namespace
{
	/** Pieces per curved edge (a straight edge is one line). */
	constexpr int32 CurveSteps = 24;

	class FShapedVolumeSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		FShapedVolumeSceneProxy(const UShapedVolumeComponent* Component)
			: FPrimitiveSceneProxy(Component)
			, Volume(Component->Volume)
			, Debug(Component->Debug)
		{
			bWillEverBeLit = false;
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View) && (Debug.bShowOutline || Debug.bShowSegments);
			Result.bDynamicRelevance = true;
			Result.bShadowRelevance = false;
			Result.bEditorPrimitiveRelevance = UseEditorCompositing(View);
			return Result;
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily,
			uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			const FMatrix& ToWorld = GetLocalToWorld();
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (!(VisibilityMap & (1 << ViewIndex)))
				{
					continue;
				}
				FPrimitiveDrawInterface* PDI = Collector.GetPDI(ViewIndex);
				// A line through Alpha space from A to B, in pieces where it may curve.
				auto Line = [&](const FVector& A, const FVector& B, const FLinearColor& Color)
				{
					const bool bCurves = Volume.Shape != EShapedVolumeShape::Box;
					const int32 Steps = bCurves ? CurveSteps : 1;
					FVector From = ToWorld.TransformPosition(Volume.LocalPoint(A));
					for (int32 Step = 1; Step <= Steps; ++Step)
					{
						const FVector To = ToWorld.TransformPosition(Volume.LocalPoint(FMath::Lerp(A, B, double(Step) / Steps)));
						PDI->DrawLine(From, To, Color, SDPG_World, Debug.Thickness);
						From = To;
					}
				};
				// The twelve edges of the box Min to Max in Alpha space.
				auto Edges = [&](const FVector& Min, const FVector& Max, const FLinearColor& Color)
				{
					for (int32 Way = 0; Way < 3; ++Way)
					{
						const int32 P = (Way + 1) % 3;
						const int32 Q = (Way + 2) % 3;
						for (const double SideP : { Min[P], Max[P] })
						{
							for (const double SideQ : { Min[Q], Max[Q] })
							{
								FVector A, B;
								A[Way] = Min[Way];
								B[Way] = Max[Way];
								A[P] = B[P] = SideP;
								A[Q] = B[Q] = SideQ;
								Line(A, B, Color);
							}
						}
					}
				};
				if (Volume.Shape == EShapedVolumeShape::Sphere)
				{
					if (Debug.bShowOutline)
					{
						// Its equator and two meridians, outer and (a shell) inner.
						for (const double Radius : { 1.0, 0.0 })
						{
							if (Radius == 0.0 && Volume.InnerRadiusCm <= KINDA_SMALL_NUMBER)
							{
								continue;
							}
							Line(FVector(Radius, 0.0, 0.5), FVector(Radius, 1.0, 0.5), Debug.OutlineColor);
							for (const double Around : { 0.0, 0.25, 0.5, 0.75 })
							{
								Line(FVector(Radius, Around, 0.0), FVector(Radius, Around, 1.0), Debug.OutlineColor);
							}
						}
					}
					continue;
				}
				if (Debug.bShowOutline)
				{
					Edges(FVector::ZeroVector, FVector::OneVector, Debug.OutlineColor);
				}
				if (Debug.bShowSegments && Volume.NumSegments() > 1)
				{
					for (int32 Segment = 0; Segment < Volume.NumSegments(); ++Segment)
					{
						FVector Min, Max;
						Volume.SegmentBounds(Segment, Min, Max);
						Edges(Min, Max, Debug.SegmentColor);
					}
				}
			}
		}

	private:
		FShapedVolume Volume;
		FShapedVolumeDebug Debug;
	};
}

UShapedVolumeComponent::UShapedVolumeComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	bHiddenInGame = true;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	CanCharacterStepUpOn = ECB_No;
	CastShadow = false;
	bUseEditorCompositing = true;
	SetCanEverAffectNavigation(false);
}

void UShapedVolumeComponent::Refresh()
{
	SetHiddenInGame(!Debug.bShowInGame);
	UpdateBounds();
	MarkRenderStateDirty();
}

void UShapedVolumeComponent::SetDebug(const FShapedVolumeDebug& InDebug)
{
	Debug = InDebug;
	Refresh();
}

void UShapedVolumeComponent::SetVolume(const FShapedVolume& InVolume)
{
	Volume = InVolume;
	Refresh();
}

void UShapedVolumeComponent::OnRegister()
{
	bHiddenInGame = !Debug.bShowInGame;
	Super::OnRegister();
}

#if WITH_EDITOR
void UShapedVolumeComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	Refresh();
}
#endif

FVector UShapedVolumeComponent::GetPoint(FVector Alpha) const
{
	return GetComponentTransform().TransformPosition(Volume.LocalPoint(Alpha));
}

FTransform UShapedVolumeComponent::GetFrame(FVector Alpha) const
{
	return Volume.LocalFrame(Alpha) * GetComponentTransform();
}

FVector UShapedVolumeComponent::GetCentre() const
{
	return GetComponentTransform().TransformPosition(Volume.LocalCentre());
}

FVector UShapedVolumeComponent::GetRandomPoint(FRandomStream& Stream, int32 Segment) const
{
	return GetPoint(Volume.RandomAlpha(Stream, Segment));
}

TArray<FVector> UShapedVolumeComponent::ScatterPoints(int32 Count, int32 Seed, float Jitter, int32 Segment) const
{
	FRandomStream Stream(Seed != 0 ? Seed : FMath::Rand());
	TArray<FVector> Alphas;
	Volume.ScatterAlphas(Count, Stream, Alphas, Jitter, Segment);
	TArray<FVector> Points;
	Points.Reserve(Alphas.Num());
	for (const FVector& Alpha : Alphas)
	{
		Points.Add(GetPoint(Alpha));
	}
	return Points;
}

TArray<FTransform> UShapedVolumeComponent::ScatterFrames(int32 Count, int32 Seed, float Jitter, int32 Segment) const
{
	FRandomStream Stream(Seed != 0 ? Seed : FMath::Rand());
	TArray<FVector> Alphas;
	Volume.ScatterAlphas(Count, Stream, Alphas, Jitter, Segment);
	TArray<FTransform> Frames;
	Frames.Reserve(Alphas.Num());
	for (const FVector& Alpha : Alphas)
	{
		Frames.Add(GetFrame(Alpha));
	}
	return Frames;
}

bool UShapedVolumeComponent::GetAlphaOf(FVector World, FVector& Alpha) const
{
	return Volume.LocalToAlpha(GetComponentTransform().InverseTransformPosition(World), Alpha);
}

bool UShapedVolumeComponent::IsPointInside(FVector World) const
{
	FVector Alpha;
	return GetAlphaOf(World, Alpha);
}

FVector UShapedVolumeComponent::GetPointInSegment(int32 Segment, FVector Alpha) const
{
	return GetPoint(Volume.SegmentAlpha(Segment, Alpha));
}

FVector UShapedVolumeComponent::GetSegmentCentre(int32 Segment) const
{
	return GetPointInSegment(Segment, FVector(0.5f));
}

int32 UShapedVolumeComponent::GetSegmentAt(FVector World) const
{
	FVector Alpha;
	return GetAlphaOf(World, Alpha) ? Volume.SegmentAt(Alpha) : INDEX_NONE;
}

FPrimitiveSceneProxy* UShapedVolumeComponent::CreateSceneProxy()
{
	return new FShapedVolumeSceneProxy(this);
}

FBoxSphereBounds UShapedVolumeComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return FBoxSphereBounds(Volume.LocalBounds().ExpandBy(1.f)).TransformBy(LocalToWorld);
}
