// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCosmeticPreviewViewport.h"
#include "MantleAccessoryPlacement.h"
#include "MantleAccessorySettings.h"
#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleEmoteRetarget.h"
#include "MantleClipAnimInstance.h"
#include "MantleCosmeticPreview.h"
#include "MantleCosmeticPreviewRetarget.h"
#include "MantleCosmeticThumbnail.h"

#include "Animation/AnimSingleNodeInstance.h"
#include "AnimationRuntime.h"
#include "SceneManagement.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Animation/AnimationAsset.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "EditorViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "ThumbnailHelpers.h"
#include "UObject/Package.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCosmeticPreviewViewportPrivate
{
	/** The thumbnail capture's scene (sky, three lights, ambient cubemap, floor at z = 0); the viewport brings its own camera. */
	class FPreviewStage : public FThumbnailPreviewScene
	{
	public:
		FPreviewStage()
			: FThumbnailPreviewScene(FThumbnailPreviewScene::FConstructionValues().SetCreateFloorPlane(true))
		{
		}

	protected:
		virtual void GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const override
		{
			OutOrigin = FVector::ZeroVector;
			OutOrbitPitch = 0.0f;
			OutOrbitYaw = 0.0f;
			OutOrbitZoom = 0.0f;
		}
	};

	/** An editor viewport client that ticks the stage's world, so an animation plays. */
	class FPreviewViewportClient : public FEditorViewportClient
	{
	public:
		FPreviewViewportClient(FPreviewScene& InStage, const TSharedRef<SEditorViewport>& InWidget)
			: FEditorViewportClient(nullptr, &InStage, InWidget)
			, Stage(InStage)
		{
			SetRealtime(true);
			ViewFOV = FMantleCosmeticThumbnail::FieldOfViewDegrees * 1.5f;
			EngineShowFlags.SetGrid(false);
		}

		/** What the camera holds whole. The view's shape is known only once the widget is laid out, so a new size frames it again. */
		void SetFrame(const FBox& Box)
		{
			FrameBox = Box;
			ApplyFrame();
		}

		const FBox& GetFrame() const { return FrameBox; }

		/** The body, drawn as a figure of its bones when it is Mantle's built-in mannequin: that mesh has nothing of its own to show. */
		TWeakObjectPtr<USkeletalMeshComponent> Figure;

		using FEditorViewportClient::Draw;
		virtual void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) override
		{
			FEditorViewportClient::Draw(View, PDI);
			const USkeletalMeshComponent* Body = Figure.Get();
			const USkeletalMesh* Mesh = Body && Body->IsVisible() ? Body->GetSkeletalMeshAsset() : nullptr;
			if (!Mesh || !FMantleBuiltInMannequin::Is(Mesh))
			{
				return;
			}
			const FReferenceSkeleton& Skeleton = Mesh->GetRefSkeleton();
			const FLinearColor Color(0.85f, 0.55f, 0.25f);
			for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
			{
				const int32 Parent = Skeleton.GetParentIndex(Bone);
				const FName Name = Skeleton.GetBoneName(Bone);
				if (Parent <= 0 || !FMantleEmoteRetarget::IsBodyBone(Name))
				{
					continue;
				}
				const FVector From = Body->GetBoneTransform(Parent).GetLocation();
				const FVector To = Body->GetBoneTransform(Bone).GetLocation();
				const FString Text = Name.ToString();
				const bool bFinger = Text.StartsWith(TEXT("thumb")) || Text.StartsWith(TEXT("index")) || Text.StartsWith(TEXT("middle"))
					|| Text.StartsWith(TEXT("ring")) || Text.StartsWith(TEXT("pinky"));
				PDI->DrawLine(From, To, Color, SDPG_World, bFinger ? 0.9f : 4.0f);
				if (Name == TEXT("head"))
				{
					DrawWireSphere(PDI, To + (To - From).GetSafeNormal() * 8.0, Color, 10.0, 16, SDPG_World, 1.0f);
				}
			}
		}

		virtual void Tick(float DeltaSeconds) override
		{
			FEditorViewportClient::Tick(DeltaSeconds);
			if (FrameBox.IsValid && Viewport && Viewport->GetSizeXY() != FramedSize)
			{
				ApplyFrame();
			}
			if (UWorld* World = Stage.GetWorld())
			{
				World->Tick(LEVELTICK_All, DeltaSeconds);
			}
		}

	private:
		void ApplyFrame()
		{
			if (!FrameBox.IsValid)
			{
				return;
			}
			FramedSize = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
			const float Fit = SMantleCosmeticPreviewViewport::FitFieldOfView(ViewFOV, FramedSize,
				GetDefault<ULevelEditorViewportSettings>()->AspectRatioAxisConstraint, AspectRatio);
			SetViewLocation(FMantleCosmeticThumbnail::FrameCamera(FrameBox, BodyViewRotation(), Fit, FMantleCosmeticThumbnail::FrameMargin));
			SetViewRotation(BodyViewRotation());
			Invalidate();
		}

		static FRotator BodyViewRotation();

		FPreviewScene& Stage;
		FBox FrameBox = FBox(ForceInit);
		FIntPoint FramedSize = FIntPoint::ZeroValue;
	};

	/** The thumbnail's body view: 20 degrees off the front (meshes face +Y), slightly from above. */
	const FRotator BodyView(-4.0f, -70.0f, 0.0f);

	FRotator FPreviewViewportClient::BodyViewRotation()
	{
		return BodyView;
	}

	USkeletalMeshComponent* MakeComponent(FPreviewScene& Stage)
	{
		USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		// No post-process Blueprint (MetaHuman's correctives): the pose the client's fit sees.
		Component->SetDisablePostProcessBlueprint(true);
		Component->SetVisibility(false);
		Stage.AddComponent(Component, FTransform::Identity);
		return Component;
	}
}

void SMantleCosmeticPreviewViewport::Construct(const FArguments& InArgs)
{
	using namespace MantleCosmeticPreviewViewportPrivate;
	Scene = MakeUnique<FPreviewStage>();
	BodyComponent = MakeComponent(*Scene);
	FaceComponent = MakeComponent(*Scene);
	GarmentComponent = MakeComponent(*Scene);
	AccessoryComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	AccessoryComponent->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	AccessoryComponent->SetGenerateOverlapEvents(false);
	AccessoryComponent->SetCanEverAffectNavigation(false);
	AccessoryComponent->SetVisibility(false);
	Scene->AddComponent(AccessoryComponent, FTransform::Identity);
	HeldSkeletalComponent = MakeComponent(*Scene);
	HeldStaticComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	HeldStaticComponent->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	HeldStaticComponent->SetGenerateOverlapEvents(false);
	HeldStaticComponent->SetCanEverAffectNavigation(false);
	HeldStaticComponent->SetVisibility(false);
	Scene->AddComponent(HeldStaticComponent, FTransform::Identity);
	// #283: never drawn, but it animates and refreshes its bones every frame: the avatar's retarget reads them.
	DriverComponent = MakeComponent(*Scene);
	DriverComponent->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	SEditorViewport::Construct(SEditorViewport::FArguments());
	static_cast<MantleCosmeticPreviewViewportPrivate::FPreviewViewportClient&>(*Client).Figure = BodyComponent;
}

SMantleCosmeticPreviewViewport::~SMantleCosmeticPreviewViewport()
{
	if (Client.IsValid())
	{
		Client->Viewport = nullptr;
	}
}

TSharedRef<FEditorViewportClient> SMantleCosmeticPreviewViewport::MakeEditorViewportClient()
{
	Client = MakeShared<MantleCosmeticPreviewViewportPrivate::FPreviewViewportClient>(*Scene, SharedThis(this));
	Client->SetViewLocation(FVector(0.0, -400.0, 100.0));
	Client->SetViewRotation(MantleCosmeticPreviewViewportPrivate::BodyView);
	return Client.ToSharedRef();
}

void SMantleCosmeticPreviewViewport::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(BodyComponent);
	Collector.AddReferencedObject(FaceComponent);
	Collector.AddReferencedObject(GarmentComponent);
	Collector.AddReferencedObject(AccessoryComponent);
	Collector.AddReferencedObject(HeldStaticComponent);
	Collector.AddReferencedObject(HeldSkeletalComponent);
	Collector.AddReferencedObject(DriverComponent);
	Collector.AddReferencedObject(Animation);
	Collector.AddReferencedObject(AvatarRetargeter);
}

USkeletalMesh* SMantleCosmeticPreviewViewport::GetShownBody() const
{
	return BodyComponent && BodyComponent->IsVisible() ? BodyComponent->GetSkeletalMeshAsset() : nullptr;
}

USkeletalMesh* SMantleCosmeticPreviewViewport::GetShownFace() const
{
	return FaceComponent && FaceComponent->IsVisible() ? FaceComponent->GetSkeletalMeshAsset() : nullptr;
}

void SMantleCosmeticPreviewViewport::Show(const FMantlePreviewView& View)
{
	if (!BodyComponent || !FaceComponent || !GarmentComponent)
	{
		return;
	}
	const bool bReady = View.State == EMantlePreviewState::Ready && View.Body;
	if (!bReady)
	{
		// While a request runs, what was shown stays; a failure or a reset clears the stage.
		if (View.State == EMantlePreviewState::Failed || View.State == EMantlePreviewState::Idle)
		{
			ClearStage();
		}
		return;
	}
	LeaveAvatarMode();
	SetHeldItem(nullptr, NAME_None, FTransform::Identity);
	AccessoryComponent->SetVisibility(false);
	AccessoryComponent->SetStaticMesh(nullptr);
	BodyComponent->SetSkeletalMeshAsset(View.Body);
	BodyComponent->EmptyOverrideMaterials();
	BodyComponent->SetVisibility(true);

	FaceComponent->SetSkeletalMeshAsset(View.Face);
	FaceComponent->EmptyOverrideMaterials();
	FaceComponent->SetVisibility(View.Face != nullptr);
	FaceComponent->SetLeaderPoseComponent(View.Face ? BodyComponent.Get() : nullptr, /*bForceUpdate*/ true);

	GarmentComponent->SetSkeletalMeshAsset(View.Garment);
	GarmentComponent->SetVisibility(View.Garment != nullptr);
	GarmentComponent->AttachToComponent(View.bGarmentFollowsFace ? FaceComponent.Get() : BodyComponent.Get(), FAttachmentTransformRules::KeepRelativeTransform);
	GarmentComponent->SetRelativeTransform(FTransform::Identity);
	GarmentComponent->SetLeaderPoseComponent(View.Garment ? (View.bGarmentFollowsFace ? FaceComponent.Get() : BodyComponent.Get()) : nullptr, /*bForceUpdate*/ true);

	ApplyAnimation();
	if (FramedTarget != View.Target.Key())
	{
		FramedTarget = View.Target.Key();
		Frame(View.Body);
	}
	if (Client.IsValid())
	{
		Client->Invalidate();
	}
}

bool SMantleCosmeticPreviewViewport::ShowOverlay(USkeletalMesh* Body, USkeletalMesh* Face, const TMap<int32, UMaterialInterface*>& BodyMaterials,
	const TMap<int32, UMaterialInterface*>& FaceMaterials, bool bFrameFace, const FString& Key)
{
	if (!BodyComponent || !FaceComponent || !GarmentComponent || !Body)
	{
		return false;
	}
	LeaveAvatarMode();
	AccessoryComponent->SetVisibility(false);
	AccessoryComponent->SetStaticMesh(nullptr);
	GarmentComponent->SetLeaderPoseComponent(nullptr);
	GarmentComponent->SetVisibility(false);
	GarmentComponent->SetSkeletalMeshAsset(nullptr);

	// The reference pose: a single-node instance with nothing to play. Fresh meshes drop the previous overrides.
	BodyComponent->SetSkeletalMeshAsset(Body);
	BodyComponent->EmptyOverrideMaterials();
	BodyComponent->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	BodyComponent->SetAnimation(nullptr);
	for (const TPair<int32, UMaterialInterface*>& Entry : BodyMaterials)
	{
		BodyComponent->SetMaterial(Entry.Key, Entry.Value);
	}
	BodyComponent->SetVisibility(true);

	FaceComponent->SetSkeletalMeshAsset(Face);
	FaceComponent->EmptyOverrideMaterials();
	for (const TPair<int32, UMaterialInterface*>& Entry : FaceMaterials)
	{
		FaceComponent->SetMaterial(Entry.Key, Entry.Value);
	}
	FaceComponent->SetVisibility(Face != nullptr);
	FaceComponent->SetLeaderPoseComponent(Face ? BodyComponent.Get() : nullptr, /*bForceUpdate*/ true);

	if (FramedTarget != Key)
	{
		FramedTarget = Key;
		Frame(bFrameFace && Face ? Face : Body);
	}
	if (Client.IsValid())
	{
		Client->Invalidate();
	}
	return true;
}

bool SMantleCosmeticPreviewViewport::ShowAccessory(UStaticMesh* Mesh, const FString& Slot, const FMantleCosmeticTransform& Attach,
	const TMap<FString, FMantleCosmeticTransform>& Sockets, FString& OutError)
{
	OutError.Reset();
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	const FMantleContractSlot* Point = Contract ? Contract->Slots.FindByPredicate([&Slot](const FMantleContractSlot& Entry) { return Entry.Id == Slot && Entry.Group == TEXT("accessory"); }) : nullptr;
	const USkeletalMesh* Body = GetShownBody();
	// #136: the slot's bone, and on which mesh: a face slot (ears, eyes, nose) on the shown face's FACIAL_* bone, every other
	// slot on the body, as before. A face slot on a face without its bone does not exist there: nothing is shown.
	const FMantleAccessoryBone Resolved = Point ? FMantleAccessorySettings::ResolveBone(*Point, GetShownFace()) : FMantleAccessoryBone();
	USkeletalMeshComponent* Carrier = Resolved.bOnFace ? FaceComponent.Get() : BodyComponent.Get();
	if (Mesh && Point && Body && !Resolved.bAvailable)
	{
		AccessoryComponent->SetVisibility(false);
		OutError = FString::Printf(TEXT("%s is worn on a MetaHuman face, and the shown face has no %s bone."), *Slot, *Resolved.Bone.ToString());
		return false;
	}
	if (!Mesh || !Point || !Body || Carrier->GetBoneIndex(Resolved.Bone) == INDEX_NONE)
	{
		AccessoryComponent->SetVisibility(false);
		OutError = TEXT("Choose an accessory mesh and a MetaHuman body with the selected attachment bone.");
		return false;
	}
	// Mantle's standardized accessory sockets sit at identity on these bones (the face slots' on the face's). An imported
	// MetaHuman need not contain Mantle sockets to preview: attaching to the contract bone reproduces the published anchor.
	AccessoryComponent->AttachToComponent(Carrier, FAttachmentTransformRules::KeepRelativeTransform, Resolved.Bone);
	// The creator sees what uploads: the reduced copy when the mesh is over the triangle limit, and centered on the socket
	// when its pivot is out of reach (the export does both).
	Mesh = const_cast<UStaticMesh*>(FMantleAccessorySettings::UploadMesh(Mesh, Contract->AccessoryClassFor(Slot)));
	AccessoryComponent->SetStaticMesh(Mesh);
	FTransform Placed = MantleAccessoryPlacement::ClampedAttach(Attach);
	const FMantleContractAccessoryBounds* Limits = Contract->AccessoryBounds.Find(Slot);
	FVector3f Recenter = FVector3f::ZeroVector;
	if (Limits)
	{
		FBox3f Bounds(Mesh->GetBoundingBox());
		Recenter = FMantleAccessorySettings::RecenterOffset(Bounds, *Limits);
		Bounds = Bounds.ShiftBy(-Recenter);
		const float Factor = MantleAccessoryPlacement::BoundsClampFactor(Bounds, Placed.GetScale3D(), Limits->MaxDimensionCm, Limits->MaxReachCm);
		Placed.SetScale3D(Placed.GetScale3D() * Factor);
	}
	AccessoryComponent->SetRelativeTransform(FTransform(FVector(-Recenter)) * MantleAccessoryPlacement::ComposeRelative(
		Placed, FTransform::Identity, Sockets.Find(Slot)));
	AccessoryComponent->SetVisibility(true);
	if (Client.IsValid()) Client->Invalidate();
	return true;
}

bool SMantleCosmeticPreviewViewport::ShowAvatar(const FMantleAvatarPreviewScene& InScene)
{
	if (!BodyComponent || !FaceComponent || !GarmentComponent || !DriverComponent || !InScene.Body)
	{
		return false;
	}
	bAvatarMode = true;
	AccessoryComponent->SetVisibility(false);
	AccessoryComponent->SetStaticMesh(nullptr);
	GarmentComponent->SetLeaderPoseComponent(nullptr);
	GarmentComponent->SetVisibility(false);
	GarmentComponent->SetSkeletalMeshAsset(nullptr);

	// The client's pose: the hidden UEFN driver plays the idle, the body copies it through the retargeter.
	const bool bRetarget = InScene.Retargeter && InScene.Driver && UMantlePreviewRetargetAnimInstance::IsRetargetNodeAvailable();
	AvatarRetargeter = bRetarget ? InScene.Retargeter : nullptr;
	DriverComponent->SetSkeletalMeshAsset(bRetarget ? InScene.Driver : nullptr);
	UMantleClipAnimInstance* ClipInstance = nullptr;
	if (bRetarget && InScene.IdleClip.IsValid())
	{
		// #535: the plugin's MAN1 idle, played as the client plays a clip (tracks bound by bone name, looped on the
		// world's clock); the root stays where the driver is.
		DriverComponent->SetAnimationMode(EAnimationMode::AnimationBlueprint);
		DriverComponent->SetAnimInstanceClass(UMantleClipAnimInstance::StaticClass());
		ClipInstance = Cast<UMantleClipAnimInstance>(DriverComponent->GetAnimInstance());
		if (ClipInstance)
		{
			FMantleClipPlayback Playback;
			Playback.bLoop = true;
			ClipInstance->SetApplyRootTranslation(false);
			ClipInstance->SetClip(InScene.IdleClip, Playback);
		}
	}
	if (bRetarget && !ClipInstance)
	{
		DriverComponent->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		const USkeleton* DriverSkeleton = InScene.Driver->GetSkeleton();
		if (InScene.Idle && DriverSkeleton && InScene.Idle->GetSkeleton() && DriverSkeleton->IsCompatibleForEditor(InScene.Idle->GetSkeleton()))
		{
			DriverComponent->PlayAnimation(InScene.Idle, /*bLooping*/ true);
		}
		else
		{
			DriverComponent->SetAnimation(nullptr);
		}
	}

	BodyComponent->SetSkeletalMeshAsset(InScene.Body);
	BodyComponent->EmptyOverrideMaterials();
	BodyComponent->SetVisibility(true);
	bool bPosed = false;
	if (bRetarget)
	{
		// The body waits for the driver's pose each frame, as the client's body waits on its driver.
		BodyComponent->AddTickPrerequisiteComponent(DriverComponent);
		BodyComponent->SetAnimationMode(EAnimationMode::AnimationBlueprint);
		BodyComponent->SetAnimInstanceClass(UMantlePreviewRetargetAnimInstance::StaticClass());
		if (UMantlePreviewRetargetAnimInstance* Instance = Cast<UMantlePreviewRetargetAnimInstance>(BodyComponent->GetAnimInstance()))
		{
			Instance->Retargeter = InScene.Retargeter;
			Instance->Source = DriverComponent;
			bPosed = true;
		}
	}
	if (!bPosed)
	{
		// The reference pose: a single-node instance with nothing to play.
		BodyComponent->RemoveTickPrerequisiteComponent(DriverComponent);
		BodyComponent->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		BodyComponent->SetAnimation(nullptr);
		DriverComponent->SetSkeletalMeshAsset(nullptr);
		AvatarRetargeter = nullptr;
	}

	FaceComponent->SetSkeletalMeshAsset(InScene.Face);
	FaceComponent->EmptyOverrideMaterials();
	FaceComponent->SetVisibility(InScene.Face != nullptr);
	FaceComponent->SetLeaderPoseComponent(InScene.Face ? BodyComponent.Get() : nullptr, /*bForceUpdate*/ true);

	if (FramedTarget != InScene.Key)
	{
		FramedTarget = InScene.Key;
		Frame(InScene.Body);
	}
	if (Client.IsValid())
	{
		Client->Invalidate();
	}
	return bPosed;
}

void SMantleCosmeticPreviewViewport::LeaveAvatarMode()
{
	if (!bAvatarMode)
	{
		return;
	}
	bAvatarMode = false;
	AvatarRetargeter = nullptr;
	if (BodyComponent && DriverComponent)
	{
		BodyComponent->RemoveTickPrerequisiteComponent(DriverComponent);
	}
	if (DriverComponent)
	{
		// Back to a single-node instance with nothing to play (the idle may have been a clip instance).
		DriverComponent->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		DriverComponent->SetAnimation(nullptr);
		DriverComponent->SetSkeletalMeshAsset(nullptr);
	}
}

void SMantleCosmeticPreviewViewport::ClearStage()
{
	LeaveAvatarMode();
	SetHeldItem(nullptr, NAME_None, FTransform::Identity);
	AccessoryComponent->SetVisibility(false);
	AccessoryComponent->SetStaticMesh(nullptr);
	for (USkeletalMeshComponent* Component : { BodyComponent.Get(), FaceComponent.Get(), GarmentComponent.Get(), DriverComponent.Get() })
	{
		if (Component)
		{
			Component->SetLeaderPoseComponent(nullptr);
			Component->SetVisibility(false);
			Component->SetSkeletalMeshAsset(nullptr);
		}
	}
	FramedTarget.Reset();
}

void SMantleCosmeticPreviewViewport::SetAnimation(UAnimationAsset* InAnimation)
{
	Animation = InAnimation;
	ApplyAnimation();
}

void SMantleCosmeticPreviewViewport::ApplyAnimation()
{
	if (!BodyComponent || !BodyComponent->GetSkeletalMeshAsset() || bAvatarMode)
	{
		// An avatar is posed by its retarget from the driver; the creator's animation applies to garments.
		return;
	}
	const USkeleton* Skeleton = BodyComponent->GetSkeletalMeshAsset()->GetSkeleton();
	const bool bPlays = Animation && Skeleton && Animation->GetSkeleton() && Skeleton->IsCompatibleForEditor(Animation->GetSkeleton());
	BodyComponent->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	if (bPlays)
	{
		BodyComponent->PlayAnimation(Animation, /*bLooping*/ true);
	}
	else
	{
		// The reference pose: a single-node instance with nothing to play.
		BodyComponent->SetAnimation(nullptr);
	}
}

void SMantleCosmeticPreviewViewport::Frame(const USkeletalMesh* Body)
{
	if (!Client.IsValid() || !Body)
	{
		return;
	}
	static_cast<MantleCosmeticPreviewViewportPrivate::FPreviewViewportClient&>(*Client).SetFrame(BodyBox(Body));
}

FBox SMantleCosmeticPreviewViewport::BodyBox(const USkeletalMesh* Body)
{
	if (!Body)
	{
		return FBox(ForceInit);
	}
	if (!FMantleBuiltInMannequin::Is(Body))
	{
		return Body->GetImportedBounds().GetBox();
	}
	// The built-in mannequin's one triangle says nothing about its size: its bones at rest do.
	TArray<FTransform> Rest;
	FAnimationRuntime::FillUpComponentSpaceTransforms(Body->GetRefSkeleton(), Body->GetRefSkeleton().GetRefBonePose(), Rest);
	FBox Box(ForceInit);
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		if (FMantleEmoteRetarget::IsBodyBone(Body->GetRefSkeleton().GetBoneName(Bone)))
		{
			Box += Rest[Bone].GetLocation();
		}
	}
	// The crown above the head bone, and the flesh around the others.
	return Box.ExpandBy(FVector(6.0, 6.0, 0.0), FVector(6.0, 6.0, 18.0));
}

float SMantleCosmeticPreviewViewport::FitFieldOfView(float ViewFOV, const FIntPoint& Size, int32 AxisConstraint, float CameraAspect)
{
	if (Size.X <= 0 || Size.Y <= 0)
	{
		return ViewFOV;
	}
	// FEditorViewportClient::CalcSceneView: which tangent the view's FOV sets, and the other from the widget's shape.
	const double Base = FMath::Tan(FMath::DegreesToRadians(static_cast<double>(ViewFOV)) * 0.5);
	const double Shape = static_cast<double>(Size.X) / Size.Y;
	const bool bMaintainX = AxisConstraint == AspectRatio_MaintainXFOV || (AxisConstraint == AspectRatio_MajorAxisFOV && Size.X > Size.Y);
	const double Vertical = bMaintainX ? Base / Shape : (CameraAspect != 0.0f ? Base / CameraAspect : Base);
	const double Horizontal = bMaintainX ? Base : Vertical * Shape;
	return static_cast<float>(FMath::RadiansToDegrees(FMath::Atan(FMath::Min(Horizontal, Vertical)) * 2.0));
}

void SMantleCosmeticPreviewViewport::PoseAt(float Time)
{
	if (BodyComponent && BodyComponent->GetSingleNodeInstance())
	{
		BodyComponent->SetPosition(Time, /*bFireNotifies*/ false);
		BodyComponent->TickAnimation(0.0f, false);
		BodyComponent->RefreshBoneTransforms();
	}
}

bool SMantleCosmeticPreviewViewport::SetHeldItem(UStreamableRenderAsset* Mesh, FName Socket, const FTransform& Local)
{
	if (!BodyComponent || !HeldStaticComponent || !HeldSkeletalComponent)
	{
		return false;
	}
	const bool bFits = Mesh && GetShownBody() && BodyComponent->DoesSocketExist(Socket);
	UStaticMesh* Static = bFits ? Cast<UStaticMesh>(Mesh) : nullptr;
	USkeletalMesh* Skeletal = bFits ? Cast<USkeletalMesh>(Mesh) : nullptr;
	HeldStaticComponent->SetStaticMesh(Static);
	HeldStaticComponent->SetVisibility(Static != nullptr);
	HeldSkeletalComponent->SetSkeletalMeshAsset(Skeletal);
	HeldSkeletalComponent->SetVisibility(Skeletal != nullptr);
	USceneComponent* Held = GetHeldItem();
	if (Held)
	{
		Held->AttachToComponent(BodyComponent, FAttachmentTransformRules::KeepRelativeTransform, Socket);
		Held->SetRelativeTransform(Local);
	}
	if (Client.IsValid())
	{
		Client->Invalidate();
	}
	return Held != nullptr;
}

USceneComponent* SMantleCosmeticPreviewViewport::GetHeldItem() const
{
	if (HeldStaticComponent && HeldStaticComponent->GetStaticMesh())
	{
		return HeldStaticComponent;
	}
	return HeldSkeletalComponent && HeldSkeletalComponent->GetSkeletalMeshAsset() ? HeldSkeletalComponent.Get() : nullptr;
}

FTransform SMantleCosmeticPreviewViewport::GetBodySocket(FName Socket) const
{
	return BodyComponent ? BodyComponent->GetSocketTransform(Socket) : FTransform::Identity;
}

FBox SMantleCosmeticPreviewViewport::GetFrameBox() const
{
	return Client.IsValid() ? static_cast<const MantleCosmeticPreviewViewportPrivate::FPreviewViewportClient&>(*Client).GetFrame() : FBox(ForceInit);
}
