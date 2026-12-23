// Copyright Joshua Eger. All Rights Reserved.
#include "SMantleWeaponBuilder.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetThumbnail.h"
#include "Engine/SkeletalMesh.h"
#include "MantlePlaceLimits.h"
#include "Engine/StaticMesh.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "MantlePreviewExport.h"
#include "MantleTestLocally.h"
#include "MantleWeaponPublish.h"
#include "MantleWeaponBuilderExport.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponBuilderPanel.h"
#include "MantleWeaponDocument.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "SMantleBuilderViewport.h"
#include "Styling/AppStyle.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Sound/SoundWave.h"
#include "MantleModelThumbnail.h"
#include "MantleThumbnailStore.h"
#include "SMantleThumbnailSection.h"
#include "MantleItemClips.h"
#include "MantleConsumableEffect.h"
#include "SMantleClipSlots.h"
#include "Animation/AnimSequence.h"

#define LOCTEXT_NAMESPACE "MantleWeaponBuilder"

const FName FMantleWeaponBuilderPanel::TabName(TEXT("MantleWeaponBuilder"));

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleWeaponBuilderPanelPrivate
{
	TSharedRef<SDockTab> SpawnWeaponBuilderTab(const FSpawnTabArgs&)
	{
		return SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			.Label(LOCTEXT("TabLabel", "Build an item"))
			[
				SNew(SMantleWeaponBuilder)
			];
	}

	FLinearColor GoodColor() { return FLinearColor(0.55f, 0.80f, 0.55f); }
	FLinearColor WarnColor() { return FLinearColor(0.95f, 0.65f, 0.25f); }

	const FMantleWeaponDocHoldInfo& HoldInfo(EMantleWeaponHold Hold)
	{
		return FMantleWeaponDocument::GetHoldInfo(MantleWeaponBuilderLogic::ToDocHold(Hold));
	}

	EMantleWeaponDocDelivery EffectiveDelivery(const UMantleWeaponSource& Source)
	{
		return Source.Delivery == EMantleWeaponSourceDelivery::Default
			? MantleWeaponBuilderLogic::UsualDelivery(MantleWeaponBuilderLogic::ToDocHold(Source.Hold))
			: static_cast<EMantleWeaponDocDelivery>(static_cast<uint8>(Source.Delivery) - 1);
	}

	EMantleWeaponDocResource EffectiveResource(const UMantleWeaponSource& Source)
	{
		const FMantleWeaponDocHoldInfo& Info = HoldInfo(Source.Hold);
		return Source.Resource == EMantleWeaponSourceResource::Default
			? Info.Resources[0]
			: static_cast<EMantleWeaponDocResource>(static_cast<uint8>(Source.Resource) - 1);
	}

	/** #905: a gun's launched round and beam say what they make (a grenade launcher, a laser rifle) in its own words. */
	FText DeliveryLabel(EMantleWeaponSourceDelivery Delivery, bool bGun = false)
	{
		switch (Delivery)
		{
		case EMantleWeaponSourceDelivery::Default: return LOCTEXT("DeliveryDefault", "Usual for this hold");
		case EMantleWeaponSourceDelivery::Hitscan: return LOCTEXT("DeliveryHitscan", "Instant shot");
		case EMantleWeaponSourceDelivery::Projectile: return bGun
			? LOCTEXT("DeliveryProjectileGun", "Flying round (grenade or rocket launcher)")
			: LOCTEXT("DeliveryProjectile", "Flying projectile");
		case EMantleWeaponSourceDelivery::Sweep: return LOCTEXT("DeliverySweep", "Melee swing");
		case EMantleWeaponSourceDelivery::Beam: return bGun
			? LOCTEXT("DeliveryBeamGun", "Beam (laser, flamethrower)")
			: LOCTEXT("DeliveryBeam", "Held beam");
		case EMantleWeaponSourceDelivery::Use: return LOCTEXT("DeliveryUse", "Use it up");
		case EMantleWeaponSourceDelivery::Signal: return LOCTEXT("DeliverySignal", "Your script decides");
		}
		return FText::GetEmpty();
	}

	FText ResourceLabel(EMantleWeaponSourceResource Resource)
	{
		switch (Resource)
		{
		case EMantleWeaponSourceResource::Default: return LOCTEXT("ResourceDefault", "Usual for this hold");
		case EMantleWeaponSourceResource::Magazine: return LOCTEXT("ResourceMagazine", "Magazine");
		case EMantleWeaponSourceResource::Quiver: return LOCTEXT("ResourceQuiver", "Quiver");
		case EMantleWeaponSourceResource::Charges: return LOCTEXT("ResourceCharges", "Charges");
		case EMantleWeaponSourceResource::None: return LOCTEXT("ResourceNone", "No ammunition");
		}
		return FText::GetEmpty();
	}

	FText StyleLabel(EMantleWeaponSourceStyle Style)
	{
		switch (Style)
		{
		case EMantleWeaponSourceStyle::Rifle: return LOCTEXT("StyleRifle", "Rifle");
		case EMantleWeaponSourceStyle::Pistol: return LOCTEXT("StylePistol", "Pistol");
		case EMantleWeaponSourceStyle::Shotgun: return LOCTEXT("StyleShotgun", "Shotgun");
		case EMantleWeaponSourceStyle::Laser: return LOCTEXT("StyleLaser", "Laser");
		case EMantleWeaponSourceStyle::Fire: return LOCTEXT("StyleFire", "Fire");
		case EMantleWeaponSourceStyle::Ice: return LOCTEXT("StyleIce", "Ice");
		case EMantleWeaponSourceStyle::Lightning: return LOCTEXT("StyleLightning", "Lightning");
		case EMantleWeaponSourceStyle::Arcane: return LOCTEXT("StyleArcane", "Arcane");
		case EMantleWeaponSourceStyle::Venom: return LOCTEXT("StyleVenom", "Venom");
		case EMantleWeaponSourceStyle::Water: return LOCTEXT("StyleWater", "Water");
		case EMantleWeaponSourceStyle::Wind: return LOCTEXT("StyleWind", "Wind");
		case EMantleWeaponSourceStyle::Rock: return LOCTEXT("StyleRock", "Rock");
		case EMantleWeaponSourceStyle::Sand: return LOCTEXT("StyleSand", "Sand");
		case EMantleWeaponSourceStyle::Void: return LOCTEXT("StyleVoid", "Void");
		case EMantleWeaponSourceStyle::Dark: return LOCTEXT("StyleDark", "Dark");
		case EMantleWeaponSourceStyle::Light: return LOCTEXT("StyleLight", "Light");
		case EMantleWeaponSourceStyle::Generic: return LOCTEXT("StyleGeneric", "Generic");
		case EMantleWeaponSourceStyle::Heal: return LOCTEXT("StyleHeal", "Heal");
		case EMantleWeaponSourceStyle::Lava: return LOCTEXT("StyleLava", "Lava");
		case EMantleWeaponSourceStyle::Nature: return LOCTEXT("StyleNature", "Nature");
		}
		return FText::GetEmpty();
	}

	FText EquipStyleLabel(const FString& Style)
	{
		if (Style == TEXT("hip")) return LOCTEXT("EquipStyleHip", "Hip draw");
		if (Style == TEXT("back")) return LOCTEXT("EquipStyleBack", "Back draw");
		if (Style == TEXT("overhead")) return LOCTEXT("EquipStyleOverhead", "Overhead flourish");
		if (Style == TEXT("bow_equip_01")) return LOCTEXT("EquipStyleBow01", "Equip 01");
		if (Style == TEXT("bow_equip_02")) return LOCTEXT("EquipStyleBow02", "Equip 02");
		if (Style == TEXT("bow_equip_03")) return LOCTEXT("EquipStyleBow03", "Equip 03");
		if (Style == TEXT("bow_equip_04")) return LOCTEXT("EquipStyleBow04", "Equip 04");
		return FText::FromString(Style);
	}

	FText DodgeStyleLabel(const FString& Style)
	{
		if (Style == TEXT("upright")) return LOCTEXT("DodgeStyleUpright", "Upright step");
		if (Style == TEXT("crouched")) return LOCTEXT("DodgeStyleCrouched", "Crouched sidestep");
		if (Style == TEXT("dash")) return LOCTEXT("DodgeStyleDash", "Long dash");
		if (Style == TEXT("sidestep")) return LOCTEXT("DodgeStyleSidestep", "Sidestep");
		return FText::FromString(Style);
	}

	FText ComboSetLabel(const FString& Set)
	{
		if (Set == TEXT("chop")) return LOCTEXT("ComboSetChop", "Chop and stab");
		if (Set == TEXT("spin")) return LOCTEXT("ComboSetSpin", "Spin");
		if (Set == TEXT("second")) return LOCTEXT("ComboSetSecond", "Second chain");
		if (Set == TEXT("punches")) return LOCTEXT("ComboSetPunches", "Punches");
		if (Set == TEXT("overhand")) return LOCTEXT("ComboSetOverhand", "Overhand");
		if (Set == TEXT("hammer")) return LOCTEXT("ComboSetHammer", "Hammer");
		if (Set == TEXT("jab_cross")) return LOCTEXT("ComboSetJabCross", "Jab and cross");
		if (Set == TEXT("quick")) return LOCTEXT("ComboSetQuick", "Quick");
		if (Set == TEXT("long")) return LOCTEXT("ComboSetLong", "Long");
		if (Set == TEXT("lunge")) return LOCTEXT("ComboSetLunge", "Lunge");
		return FText::FromString(Set);
	}

	FText QuiverLabel(const FString& Position)
	{
		if (Position == TEXT("back")) return LOCTEXT("QuiverBack", "Over the shoulder");
		if (Position == TEXT("hip")) return LOCTEXT("QuiverHip", "At the hip");
		if (Position == TEXT("side")) return LOCTEXT("QuiverSide", "At the side");
		return FText::FromString(Position);
	}

	FText ShootingStyleLabel(const FString& Style)
	{
		if (Style == TEXT("a")) return LOCTEXT("ShootingStyleA", "Classic archer");
		if (Style == TEXT("c")) return LOCTEXT("ShootingStyleC", "Held flat, like a crossbow");
		return FText::FromString(Style);
	}

	/** Round 4 step 2: what a tap and what a hold do on a staff, in plain words. */
	FText TapLookLabel(const FString& Look)
	{
		if (Look == TEXT("bolt")) return LOCTEXT("TapLookBolt", "Bolt from the staff (taps take turns)");
		if (Look == TEXT("handFireball")) return LOCTEXT("TapLookHandFireball", "Fireball from the left hand");
		if (Look == TEXT("aimedShock")) return LOCTEXT("TapLookAimedShock", "Aimed shock");
		return FText::FromString(Look);
	}

	FText StanceLabel(const FString& Stance)
	{
		if (Stance == TEXT("ready")) return LOCTEXT("StanceReady", "Ready");
		if (Stance == TEXT("shoulder")) return LOCTEXT("StanceShoulder", "On the shoulder");
		if (Stance == TEXT("greatsword")) return LOCTEXT("StanceGreatsword", "Greatsword");
		if (Stance == TEXT("longsword")) return LOCTEXT("StanceLongsword", "Longsword");
		if (Stance == TEXT("wizard")) return LOCTEXT("StanceWizard", "Wizard");
		if (Stance == TEXT("battleMage")) return LOCTEXT("StanceBattleMage", "Battle Mage");
		return FText::FromString(Stance);
	}

	FText HoldLookLabel(const FString& Look)
	{
		if (Look == TEXT("beam")) return LOCTEXT("HoldLookBeam", "Beam");
		if (Look == TEXT("chargedBlast")) return LOCTEXT("HoldLookChargedBlast", "Charged blast");
		if (Look == TEXT("handFireballHeld")) return LOCTEXT("HoldLookHandFireballHeld", "Fireball held in the left hand");
		if (Look == TEXT("skyCall")) return LOCTEXT("HoldLookSkyCall", "Sky call");
		if (Look == TEXT("groundChannel")) return LOCTEXT("HoldLookGroundChannel", "Beam from the planted staff");
		if (Look == TEXT("whirlCharge")) return LOCTEXT("HoldLookWhirlCharge", "Whirl charge");
		if (Look == TEXT("whirlBeam")) return LOCTEXT("HoldLookWhirlBeam", "Whirl beam");
		return FText::FromString(Look);
	}

	FText BuilderHoldBlurb(EMantleWeaponHold Hold)
	{
		switch (Hold)
		{
		case EMantleWeaponHold::Pistol: return LOCTEXT("BlurbPistol", "A small gun held in one hand.");
		case EMantleWeaponHold::Revolver: return LOCTEXT("BlurbRevolver", "A heavy one-handed gun with a few strong shots.");
		case EMantleWeaponHold::Rifle: return LOCTEXT("BlurbRifle", "A long gun held with two hands and raised to aim.");
		case EMantleWeaponHold::Smg: return LOCTEXT("BlurbSmg", "A short, fast two-handed gun.");
		case EMantleWeaponHold::Dmr: return LOCTEXT("BlurbDmr", "A long, accurate gun for single shots at range.");
		case EMantleWeaponHold::PumpShotgun: return LOCTEXT("BlurbShotgun", "A two-handed shotgun you load one shell at a time.");
		case EMantleWeaponHold::BoltSniper: return LOCTEXT("BlurbSniper", "A long gun with a bolt and powerful shots.");
		case EMantleWeaponHold::Lmg: return LOCTEXT("BlurbLmg", "A large two-handed gun that fires for a long time.");
		case EMantleWeaponHold::Melee1h: return LOCTEXT("BlurbMelee1h", "A one-handed blade for quick swings and heavy strikes.");
		case EMantleWeaponHold::Melee2h: return LOCTEXT("BlurbMelee2h", "A large blade held in both hands.");
		case EMantleWeaponHold::Spear: return LOCTEXT("BlurbSpear", "A long weapon for thrusts.");
		case EMantleWeaponHold::Staff: return LOCTEXT("BlurbStaff", "A casting weapon that fires a held beam, a few casts at a time.");
		case EMantleWeaponHold::Bow: return LOCTEXT("BlurbBow", "Hold to draw, then release an arrow from a two-handed bow.");
		case EMantleWeaponHold::Unarmed: return LOCTEXT("BlurbUnarmed", "Knuckles, claws or a gauntlet worn on the hand; it plays the fist animations. Empty hands are already built in.");
		case EMantleWeaponHold::Shield: return LOCTEXT("BlurbShield", "A left-hand shield for blocking and bashing.");
		case EMantleWeaponHold::Throwable: return LOCTEXT("BlurbThrowable", "A one-handed item thrown at a target.");
		case EMantleWeaponHold::Consumable: return LOCTEXT("BlurbConsumable", "A potion, medkit or snack the character drinks, eats or uses up to heal.");
		case EMantleWeaponHold::Item: return LOCTEXT("BlurbItem", "Anything the character holds and uses; your place's script decides what using it does.");
		case EMantleWeaponHold::Count: break;
		}
		return FText::GetEmpty();
	}

	FString FriendlyFitWords(FString Text)
	{
		Text = MantleWeaponBuilderLogic::PlainWords(Text);
		Text.ReplaceInline(TEXT("gun"), TEXT("weapon"), ESearchCase::IgnoreCase);
		return Text;
	}

	FText FriendlyRoleHelp(const FMantleBuilderPointRole& Role, EMantleWeaponHold Hold)
	{
		if (Role.Role == FName(TEXT("Grip")) && Hold == EMantleWeaponHold::Shield)
		{
			return LOCTEXT("ShieldGripHelp", "Place this point in the middle of the left palm where the hand holds the shield.");
		}
		return FText::FromString(FriendlyFitWords(Role.Help.ToString()));
	}

	FText PartRoleLabel(EMantleWeaponSourcePartRole Role)
	{
		switch (Role)
		{
		case EMantleWeaponSourcePartRole::Magazine: return LOCTEXT("PartMagazine", "Magazine");
		case EMantleWeaponSourcePartRole::Round: return LOCTEXT("PartRound", "Round or shell");
		case EMantleWeaponSourcePartRole::Arrow: return LOCTEXT("PartArrow", "Arrow");
		}
		return FText::GetEmpty();
	}

	FText FriendlyRoleLabel(const FMantleBuilderPointRole& Role, EMantleWeaponHold Hold)
	{
		const FString Name = Role.Role.ToString();
		if (Name == TEXT("Grip_R")) return LOCTEXT("RoleRightHand", "Right hand");
		if (Name == TEXT("Grip_L")) return LOCTEXT("RoleLeftHand", "Left hand");
		if (Name == TEXT("Grip")) return Hold == EMantleWeaponHold::Shield ? LOCTEXT("RoleShieldGrip", "Left hand on shield") : FText::FromString(Name);
		if (Name == TEXT("EdgeBase")) return LOCTEXT("RoleEdgeBase", "Blade base");
		if (Name == TEXT("EdgeTip")) return LOCTEXT("RoleEdgeTip", "Blade tip");
		if (Name == TEXT("Tip")) return LOCTEXT("RoleTip", "Weapon point");
		if (Name == TEXT("Focus")) return LOCTEXT("RoleFocus", "Cast point");
		if (Name == TEXT("StringTop")) return LOCTEXT("RoleStringTop", "Top of string");
		if (Name == TEXT("StringBottom")) return LOCTEXT("RoleStringBottom", "Bottom of string");
		if (Name == TEXT("Nock")) return LOCTEXT("RoleNock", "Arrow position");
		if (Name == TEXT("Sight")) return LOCTEXT("RoleSight", "Aim point");
		if (Name == TEXT("Muzzle")) return LOCTEXT("RoleMuzzle", "Shot origin");
		if (Name == TEXT("Magazine")) return LOCTEXT("RoleMagazine", "Magazine position");
		if (Name == TEXT("ShellEject")) return LOCTEXT("RoleShellEject", "Case exit");
		if (Name == TEXT("Face")) return LOCTEXT("RoleFace", "Shield face");
		return FText::FromString(Name);
	}

	template<typename TValue>
	TSharedRef<SWidget> MakeChoiceControl(const TArray<TPair<TValue, FText>>& Choices, TFunction<TValue()> Get, TFunction<void(TValue)> Set)
	{
		using FChoice = TPair<TValue, FText>;
		using FItem = TSharedPtr<FChoice>;
		TSharedRef<TArray<FItem>> Items = MakeShared<TArray<FItem>>();
		for (const TPair<TValue, FText>& Choice : Choices)
		{
			Items->Add(MakeShared<FChoice>(Choice));
		}
		TSharedPtr<TArray<FItem>> KeepAlive = Items;
		return SNew(SComboBox<FItem>)
			.OptionsSource(KeepAlive.Get())
			.OnGenerateWidget_Lambda([KeepAlive](FItem Item)
			{
				return SNew(STextBlock).Text(Item.IsValid() ? Item->Value : FText::GetEmpty());
			})
			.OnSelectionChanged_Lambda([Set](FItem Item, ESelectInfo::Type)
			{
				if (Item.IsValid()) Set(Item->Key);
			})
			[
				SNew(STextBlock).Text_Lambda([KeepAlive, Get]
				{
					const TValue Current = Get();
					for (const FItem& Item : *KeepAlive)
						if (Item.IsValid() && Item->Key == Current) return Item->Value;
					return KeepAlive->IsEmpty() ? FText::GetEmpty() : KeepAlive->Last()->Value;
				})
			];
	}

	/** Round 4 step 2: a choice list that is asked again each time it opens (GetChoices), for options that depend on other settings (a staff's hold
	 *  looks follow its beam and its charge). The shown value is Get's, found in the list as it stands now (empty when it is not offered). */
	template<typename TValue>
	TSharedRef<SWidget> MakeLiveChoiceControl(TFunction<TArray<TPair<TValue, FText>>()> GetChoices, TFunction<TValue()> Get, TFunction<void(TValue)> Set)
	{
		using FChoice = TPair<TValue, FText>;
		using FItem = TSharedPtr<FChoice>;
		TSharedRef<TArray<FItem>> Items = MakeShared<TArray<FItem>>();
		const TFunction<void()> Fill = [Items, GetChoices]()
		{
			Items->Reset();
			for (const TPair<TValue, FText>& Choice : GetChoices())
			{
				Items->Add(MakeShared<FChoice>(Choice));
			}
		};
		Fill();
		TSharedPtr<TArray<FItem>> KeepAlive = Items;
		return SNew(SComboBox<FItem>)
			.OptionsSource(KeepAlive.Get())
			.OnComboBoxOpening_Lambda([Fill]() { Fill(); })
			.OnGenerateWidget_Lambda([KeepAlive](FItem Item)
			{
				return SNew(STextBlock).Text(Item.IsValid() ? Item->Value : FText::GetEmpty());
			})
			.OnSelectionChanged_Lambda([Set](FItem Item, ESelectInfo::Type)
			{
				if (Item.IsValid()) Set(Item->Key);
			})
			[
				SNew(STextBlock).Text_Lambda([KeepAlive, Get, GetChoices]
				{
					const TValue Current = Get();
					for (const TPair<TValue, FText>& Choice : GetChoices())
						if (Choice.Key == Current) return Choice.Value;
					return FText::GetEmpty();
				})
			];
	}

	TSharedRef<SWidget> MakeVectorControl(TFunction<FVector()> Get, TFunction<void(const FVector&)> Set, float Min, float Max, float Delta)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Row->AddSlot().FillWidth(1.f).Padding(Axis == 0 ? 0.f : 4.f, 0.f, 0.f, 0.f)
			[
				SNew(SSpinBox<float>)
				.MinValue(Min).MaxValue(Max).MinSliderValue(Min).MaxSliderValue(Max).Delta(Delta)
				.MinFractionalDigits(1).MaxFractionalDigits(2)
				.Value_Lambda([Get, Axis] { return static_cast<float>(Get()[Axis]); })
				.OnValueChanged_Lambda([Get, Set, Axis](float Value)
				{
					FVector Vector = Get();
					Vector[Axis] = Value;
					Set(Vector);
				})
				.OnValueCommitted_Lambda([Get, Set, Axis](float Value, ETextCommit::Type)
				{
					FVector Vector = Get();
					Vector[Axis] = Value;
					Set(Vector);
				})
			];
		}
		return Row;
	}

	TSharedRef<SWidget> MakeMeshOrSoundPicker(TFunction<FSoftObjectPath()> Get, TFunction<void(const FSoftObjectPath&)> Set, bool bSound)
	{
		return SNew(SObjectPropertyEntryBox)
			.AllowedClass(UObject::StaticClass())
			.DisplayThumbnail(false)
			.AllowClear(true)
			.ObjectPath_Lambda([Get] { return Get().ToString(); })
			.OnShouldFilterAsset_Lambda([bSound](const FAssetData& Asset)
			{
				if (bSound)
				{
					return Asset.AssetClassPath != USoundWave::StaticClass()->GetClassPathName();
				}
				return Asset.AssetClassPath != UStaticMesh::StaticClass()->GetClassPathName()
					&& Asset.AssetClassPath != USkeletalMesh::StaticClass()->GetClassPathName();
			})
			.OnObjectChanged_Lambda([Set](const FAssetData& Asset)
			{
				Set(Asset.IsValid() ? Asset.ToSoftObjectPath() : FSoftObjectPath());
			});
	}

	FText PartActionLabel(EMantleWeaponSourceAction Action)
	{
		switch (Action)
		{
		case EMantleWeaponSourceAction::Equip: return LOCTEXT("PartActionEquip", "Equip");
		case EMantleWeaponSourceAction::Holster: return LOCTEXT("PartActionHolster", "Put away");
		case EMantleWeaponSourceAction::Idle: return LOCTEXT("PartActionIdle", "Idle");
		case EMantleWeaponSourceAction::Fire: return LOCTEXT("PartActionFire", "Fire");
		case EMantleWeaponSourceAction::FireLast: return LOCTEXT("PartActionFireLast", "Last shot");
		case EMantleWeaponSourceAction::ReloadTactical: return LOCTEXT("PartActionReload", "Reload");
		case EMantleWeaponSourceAction::ReloadEmpty: return LOCTEXT("PartActionReloadEmpty", "Reload empty");
		case EMantleWeaponSourceAction::ReloadStart: return LOCTEXT("PartActionReloadStart", "Reload starts");
		case EMantleWeaponSourceAction::ReloadStartEmpty: return LOCTEXT("PartActionReloadStartEmpty", "Empty reload starts");
		case EMantleWeaponSourceAction::ReloadLoop: return LOCTEXT("PartActionReloadLoop", "Reloading each round");
		case EMantleWeaponSourceAction::ReloadEnd: return LOCTEXT("PartActionReloadEnd", "Reload ends");
		case EMantleWeaponSourceAction::ReloadPartial: return LOCTEXT("PartActionReloadPartial", "Partial reload");
		case EMantleWeaponSourceAction::Attack: return LOCTEXT("PartActionAttack", "Attack");
		case EMantleWeaponSourceAction::Heavy: return LOCTEXT("PartActionHeavy", "Heavy attack");
		case EMantleWeaponSourceAction::Block: return LOCTEXT("PartActionBlock", "Block");
		case EMantleWeaponSourceAction::Throw: return LOCTEXT("PartActionThrow", "Throw");
		case EMantleWeaponSourceAction::Cast: return LOCTEXT("PartActionCast", "Cast");
		case EMantleWeaponSourceAction::Nock: return LOCTEXT("PartActionNock", "Nock arrow");
		case EMantleWeaponSourceAction::Draw: return LOCTEXT("PartActionDraw", "Draw bow");
		case EMantleWeaponSourceAction::Release: return LOCTEXT("PartActionRelease", "Release arrow");
		}
		return FText::GetEmpty();
	}

	bool IsFirearm(EMantleWeaponHold Hold)
	{
		return static_cast<uint8>(Hold) <= static_cast<uint8>(EMantleWeaponHold::Lmg);
	}

	bool PartRoleAllowed(EMantleWeaponHold Hold, EMantleWeaponSourcePartRole Role)
	{
		const FMantleWeaponDocHoldInfo& Info = HoldInfo(Hold);
		switch (Role)
		{
		case EMantleWeaponSourcePartRole::Magazine: return Info.Roles.Contains(EMantleWeaponDocRole::Magazine);
		case EMantleWeaponSourcePartRole::Round: return Info.StowedRoles.Contains(EMantleWeaponDocRole::Round);
		case EMantleWeaponSourcePartRole::Arrow: return Info.StowedRoles.Contains(EMantleWeaponDocRole::Arrow);
		}
		return false;
	}

	TArray<TPair<EMantleWeaponSourcePartRole, FText>> PartRoleChoices(EMantleWeaponHold Hold)
	{
		TArray<TPair<EMantleWeaponSourcePartRole, FText>> Out;
		for (uint8 Index = 0; Index <= static_cast<uint8>(EMantleWeaponSourcePartRole::Arrow); ++Index)
		{
			const auto Role = static_cast<EMantleWeaponSourcePartRole>(Index);
			if (PartRoleAllowed(Hold, Role)) Out.Emplace(Role, PartRoleLabel(Role));
		}
		return Out;
	}

	TArray<EMantleWeaponSourceAction> DefaultPartActions(EMantleWeaponHold Hold, EMantleWeaponSourcePartRole Role)
	{
		TArray<EMantleWeaponSourceAction> Out;
		for (EMantleWeaponDocAction Action : HoldInfo(Hold).Actions)
		{
			const bool bShow = Role == EMantleWeaponSourcePartRole::Arrow
				? Action == EMantleWeaponDocAction::Nock || Action == EMantleWeaponDocAction::Draw || Action == EMantleWeaponDocAction::Release
				: Action >= EMantleWeaponDocAction::ReloadTactical && Action <= EMantleWeaponDocAction::ReloadPartial;
			if (bShow) Out.Add(static_cast<EMantleWeaponSourceAction>(Action));
		}
		return Out;
	}

	TArray<EMantleWeaponSourceAction> PartActionChoices(EMantleWeaponHold Hold, EMantleWeaponSourcePartRole Role)
	{
		if (!HoldInfo(Hold).StowedRoles.Contains(Role == EMantleWeaponSourcePartRole::Arrow ? EMantleWeaponDocRole::Arrow : EMantleWeaponDocRole::Round)) return {};
		return DefaultPartActions(Hold, Role);
	}

	TArray<TPair<EMantleWeaponSourceStyle, FText>> AllStyles()
	{
		TArray<TPair<EMantleWeaponSourceStyle, FText>> Out;
		for (uint8 Index = 0; Index <= static_cast<uint8>(EMantleWeaponSourceStyle::Nature); ++Index)
		{
			const auto Style = static_cast<EMantleWeaponSourceStyle>(Index);
			Out.Emplace(Style, StyleLabel(Style));
		}
		return Out;
	}

	/** #904: the elements (laser, fire, ice...) or the firearm styles (rifle, pistol, shotgun). Which a weapon picks from:
	 *  MantleWeaponBuilderLogic::PicksElement (#905: a gun's flying round or beam takes the elements too). */
	TArray<TPair<EMantleWeaponSourceStyle, FText>> StyleChoices(bool bElements)
	{
		TArray<TPair<EMantleWeaponSourceStyle, FText>> Out = AllStyles();
		Out.RemoveAll([bElements](const TPair<EMantleWeaponSourceStyle, FText>& Style)
			{ return FMantleWeaponDocument::IsElement(static_cast<EMantleWeaponDocEffects>(Style.Key)) != bElements; });
		return Out;
	}

	/** A label on the left and a control on the right, one setting per row. */
	TSharedRef<SWidget> MakeRow(const FText& Label, const FText& Tooltip, const TSharedRef<SWidget>& Control)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 4.f, 12.f, 4.f)
			[
				SNew(SBox).WidthOverride(190.f)
				[
					SNew(STextBlock).Text(Label).ToolTipText(Tooltip)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 4.f)
			[
				SNew(SBox).WidthOverride(220.f)
				[
					Control
				]
			];
	}

	TSharedRef<SWidget> MakeFloatSpin(float Min, float Max, float Delta, TFunction<float()> Get, TFunction<void(float)> Set)
	{
		return SNew(SSpinBox<float>)
			.MinValue(Min)
			.MaxValue(Max)
			.MinSliderValue(Min)
			.MaxSliderValue(Max)
			.Delta(Delta)
			.MinFractionalDigits(1)
			.MaxFractionalDigits(2)
			.Value_Lambda([Get] { return Get(); })
			.OnValueChanged_Lambda([Set](float Value) { Set(Value); })
			.OnValueCommitted_Lambda([Set](float Value, ETextCommit::Type) { Set(Value); });
	}

	TSharedRef<SWidget> MakeIntSpin(int32 Min, int32 Max, TFunction<int32()> Get, TFunction<void(int32)> Set)
	{
		return SNew(SSpinBox<int32>)
			.MinValue(Min)
			.MaxValue(Max)
			.MinSliderValue(Min)
			.MaxSliderValue(Max)
			.Value_Lambda([Get] { return Get(); })
			.OnValueChanged_Lambda([Set](int32 Value) { Set(Value); })
			.OnValueCommitted_Lambda([Set](int32 Value, ETextCommit::Type) { Set(Value); });
	}

	/** #234: the rows of one attachment that make it an option (a sight, a muzzle device, a light...): its slot, whether it comes fitted, the stats it scales,
	 *  what it hides and its slot's own settings. Each row reads and writes the same field the weapon file has, so a file round-trips unchanged. */
	TSharedRef<SWidget> MakeAttachmentOptionRows(TWeakObjectPtr<UMantleWeaponSource> Weak, const int32 Index, TFunction<void()> Refresh)
	{
		const auto Attachment = [Weak, Index]() -> FMantleWeaponSourceAttachment*
		{
			UMantleWeaponSource* Source = Weak.Get();
			return Source && Source->Attachments.IsValidIndex(Index) ? &Source->Attachments[Index] : nullptr;
		};
		const auto Slot = [Attachment] { const FMantleWeaponSourceAttachment* A = Attachment(); return A ? A->Slot : EMantleWeaponSourceSlot::Fixed; };
		const auto SlotIs = [Slot](const EMantleWeaponSourceSlot Wanted) { return Slot() == Wanted; };
		const auto ShownWhen = [](TFunction<bool()> Condition) { return TAttribute<EVisibility>::CreateLambda([Condition] { return Condition() ? EVisibility::Visible : EVisibility::Collapsed; }); };
		const auto Check = [Attachment](const FText& Label, TFunction<bool(const FMantleWeaponSourceAttachment&)> Get, TFunction<void(FMantleWeaponSourceAttachment&, bool)> Set) -> TSharedRef<SWidget>
		{
			return SNew(SCheckBox)
				.IsChecked_Lambda([Attachment, Get] { const FMantleWeaponSourceAttachment* A = Attachment(); return A && Get(*A) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Attachment, Set](ECheckBoxState State) { if (FMantleWeaponSourceAttachment* A = Attachment()) Set(*A, State == ECheckBoxState::Checked); })
				[
					SNew(STextBlock).Text(Label)
				];
		};
		const auto Spin = [Attachment](const FText& Label, const FText& Tip, const float Min, const float Max, const float Delta, TFunction<float(const FMantleWeaponSourceAttachment&)> Get,
			TFunction<void(FMantleWeaponSourceAttachment&, float)> Set) -> TSharedRef<SWidget>
		{
			return MakeRow(Label, Tip, MakeFloatSpin(Min, Max, Delta,
				[Attachment, Get] { const FMantleWeaponSourceAttachment* A = Attachment(); return A ? Get(*A) : 0.f; },
				[Attachment, Set](float Value) { if (FMantleWeaponSourceAttachment* A = Attachment()) Set(*A, Value); }));
		};
		const auto ColorRow = [Attachment](const FText& Label, TFunction<FColor(const FMantleWeaponSourceAttachment&)> Get, TFunction<void(FMantleWeaponSourceAttachment&, FColor)> Set) -> TSharedRef<SWidget>
		{
			return MakeRow(Label, LOCTEXT("OptionColorTip", "Red, green and blue, each 0 to 255."), MakeVectorControl(
				[Attachment, Get] { const FMantleWeaponSourceAttachment* A = Attachment(); const FColor C = A ? Get(*A) : FColor::White; return FVector(C.R, C.G, C.B); },
				[Attachment, Set](const FVector& V)
				{
					if (FMantleWeaponSourceAttachment* A = Attachment())
					{
						Set(*A, FColor(static_cast<uint8>(FMath::Clamp(V.X, 0.0, 255.0)), static_cast<uint8>(FMath::Clamp(V.Y, 0.0, 255.0)), static_cast<uint8>(FMath::Clamp(V.Z, 0.0, 255.0))));
					}
				}, 0.f, 255.f, 1.f));
		};
		// A comma list of names (hideAttachments, hideBones).
		const auto NameList = [Attachment](const FText& Label, const FText& Tip, TFunction<TArray<FString>&(FMantleWeaponSourceAttachment&)> Field) -> TSharedRef<SWidget>
		{
			return MakeRow(Label, Tip,
				SNew(SEditableTextBox)
				.Text_Lambda([Attachment, Field] { FMantleWeaponSourceAttachment* A = Attachment(); return A ? FText::FromString(FString::Join(Field(*A), TEXT(", "))) : FText::GetEmpty(); })
				.OnTextCommitted_Lambda([Attachment, Field](const FText& Value, ETextCommit::Type)
				{
					FMantleWeaponSourceAttachment* A = Attachment();
					if (!A) return;
					TArray<FString> Names;
					Value.ToString().ParseIntoArray(Names, TEXT(","), true);
					TArray<FString>& Out = Field(*A);
					Out.Reset();
					for (FString& Name : Names)
					{
						Name.TrimStartAndEndInline();
						if (!Name.IsEmpty() && Out.Num() < 8) Out.AddUnique(Name);
					}
				}));
		};

		// The slots this weapon's hold takes: Fixed first.
		const EMantleWeaponHold Hold = Weak.IsValid() ? Weak->Hold : EMantleWeaponHold::Rifle;
		TArray<TPair<EMantleWeaponSourceSlot, FText>> Slots;
		Slots.Emplace(EMantleWeaponSourceSlot::Fixed, LOCTEXT("SlotFixed", "Fixed detail (always there)"));
		for (const EMantleWeaponDocSlot DocSlot : HoldInfo(Hold).AttachmentSlots)
		{
			const EMantleWeaponSourceSlot Source = static_cast<EMantleWeaponSourceSlot>(static_cast<int32>(DocSlot) + 1);
			static const FText Names[] = { LOCTEXT("SlotSight", "Sight"), LOCTEXT("SlotMuzzle", "Muzzle"), LOCTEXT("SlotUnderbarrel", "Underbarrel"),
				LOCTEXT("SlotMagazine", "Magazine"), LOCTEXT("SlotLight", "Light"), LOCTEXT("SlotExtra", "Look only (charm, wrap, skin)") };
			Slots.Emplace(Source, Names[static_cast<int32>(DocSlot)]);
		}
		const TArray<FString> StatNames = HoldInfo(Hold).AttachmentStats;
		const auto Takes = [StatNames](const TCHAR* Stat) { return StatNames.Contains(Stat); };

		const auto IsOption = [Slot] { return Slot() != EMantleWeaponSourceSlot::Fixed; };
		const auto OptionWithStats = [Slot] { return Slot() != EMantleWeaponSourceSlot::Fixed && Slot() != EMantleWeaponSourceSlot::Extra; };
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		Box->AddSlot().AutoHeight().Padding(0.f, 4.f)
		[
			MakeRow(LOCTEXT("OptionSlot", "Slot"),
				LOCTEXT("OptionSlotTip", "A detail in a slot is an option: it shows only while a place's script (or the weapon's start setting) has it fitted, one option per slot at a time. A fixed detail is always there."),
				MakeChoiceControl<EMantleWeaponSourceSlot>(Slots, Slot,
					[Attachment, Refresh](EMantleWeaponSourceSlot Value)
					{
						FMantleWeaponSourceAttachment* A = Attachment();
						if (A && A->Slot != Value)
						{
							A->Slot = Value;
							if (Value == EMantleWeaponSourceSlot::Fixed) A->bFitted = false;
							Refresh();
						}
					}))
		];
		if (HoldInfo(Hold).bHasBipod)
		{
			const TArray<TPair<EMantleWeaponSourceBipodPart, FText>> BipodParts = {
				{ EMantleWeaponSourceBipodPart::None, LOCTEXT("BipodPartNone", "Not part of a bipod") },
				{ EMantleWeaponSourceBipodPart::Folded, LOCTEXT("BipodPartFolded", "The folded bipod") },
				{ EMantleWeaponSourceBipodPart::Deployed, LOCTEXT("BipodPartDeployed", "The deployed bipod") } };
			Box->AddSlot().AutoHeight().Padding(0.f, 4.f)
			[
				SNew(SBox).Visibility(ShownWhen([Slot] { return Slot() == EMantleWeaponSourceSlot::Fixed; }))
				[
					MakeRow(LOCTEXT("BipodPart", "Bipod"),
						LOCTEXT("BipodPartTip", "For a rifle with a bipod, mark one detail as the folded bipod and one as the deployed bipod. The game shows the right one, and the rifle is steadier while the bipod is down."),
						MakeChoiceControl<EMantleWeaponSourceBipodPart>(BipodParts,
							[Attachment] { const FMantleWeaponSourceAttachment* A = Attachment(); return A ? A->BipodPart : EMantleWeaponSourceBipodPart::None; },
							[Attachment, Weak](EMantleWeaponSourceBipodPart Value)
							{
								FMantleWeaponSourceAttachment* A = Attachment();
								if (!A) return;
								// One detail of each half: marking this one unmarks another.
								for (FMantleWeaponSourceAttachment& Other : Weak->Attachments)
								{
									if (Other.BipodPart == Value) Other.BipodPart = EMantleWeaponSourceBipodPart::None;
								}
								A->BipodPart = Value;
							}))
				]
			];
			// The weapon's own two numbers, shown on the detail that is the deployed half.
			const auto IsDeployed = [Attachment, Slot]
			{
				const FMantleWeaponSourceAttachment* A = Attachment();
				return A && Slot() == EMantleWeaponSourceSlot::Fixed && A->BipodPart == EMantleWeaponSourceBipodPart::Deployed;
			};
			Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SBox).Visibility(ShownWhen(IsDeployed))
				[
					MakeRow(LOCTEXT("BipodSway", "Sway left on the bipod (0–1)"),
						LOCTEXT("BipodSwayTip", "How much of the usual sway is left while the bipod is down: 0 is perfectly steady, 1 is no help. 0.25 is the usual."),
						MakeFloatSpin(0.f, 1.f, 0.05f,
							[Weak] { const UMantleWeaponSource* Source = Weak.Get(); return Source ? Source->BipodSwayScale : 0.f; },
							[Weak](float Value) { if (UMantleWeaponSource* Source = Weak.Get()) Source->BipodSwayScale = FMath::Clamp(Value, 0.f, 1.f); }))
				]
			];
			Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SBox).Visibility(ShownWhen(IsDeployed))
				[
					MakeRow(LOCTEXT("BipodRecoil", "Recoil left on the bipod (0–1)"),
						LOCTEXT("BipodRecoilTip", "How much of the usual recoil is left while the bipod is down: 0 is none, 1 is no help. 0.5 is the usual."),
						MakeFloatSpin(0.f, 1.f, 0.05f,
							[Weak] { const UMantleWeaponSource* Source = Weak.Get(); return Source ? Source->BipodRecoilScale : 0.f; },
							[Weak](float Value) { if (UMantleWeaponSource* Source = Weak.Get()) Source->BipodRecoilScale = FMath::Clamp(Value, 0.f, 1.f); }))
				]
			];
		}
		Box->AddSlot().AutoHeight().Padding(0.f, 3.f)
		[
			SNew(SBox).Visibility(ShownWhen(IsOption))
			[
				Check(LOCTEXT("OptionFitted", "Fitted when the weapon is new"), [](const FMantleWeaponSourceAttachment& A) { return A.bFitted; },
					[](FMantleWeaponSourceAttachment& A, bool V) { A.bFitted = V; })
			]
		];
		const auto StatRow = [&](const TCHAR* Stat, const FText& Label, TFunction<float(const FMantleWeaponSourceAttachment&)> Get, TFunction<void(FMantleWeaponSourceAttachment&, float)> Set)
		{
			if (!Takes(Stat)) return;
			Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SBox).Visibility(ShownWhen(OptionWithStats))
				[
					Spin(Label, LOCTEXT("OptionStatTip", "Multiplies this number while the option is fitted: 0.25 to 4, 1 changes nothing."), 0.25f, 4.f, 0.05f, Get, Set)
				]
			];
		};
		StatRow(TEXT("damage"), LOCTEXT("StatDamage", "Damage x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.Damage; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.Damage = V; });
		StatRow(TEXT("fireRate"), LOCTEXT("StatFireRate", "Fire rate x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.FireRate; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.FireRate = V; });
		StatRow(TEXT("spread"), LOCTEXT("StatSpread", "Spread x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.Spread; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.Spread = V; });
		StatRow(TEXT("recoil"), LOCTEXT("StatRecoil", "Recoil x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.Recoil; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.Recoil = V; });
		StatRow(TEXT("reloadTime"), LOCTEXT("StatReload", "Reload time x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.ReloadTime; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.ReloadTime = V; });
		StatRow(TEXT("magazineSize"), LOCTEXT("StatMagazine", "Magazine size x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.MagazineSize; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.MagazineSize = V; });
		StatRow(TEXT("range"), LOCTEXT("StatRange", "Range x"), [](const FMantleWeaponSourceAttachment& A) { return A.Stats.Range; }, [](FMantleWeaponSourceAttachment& A, float V) { A.Stats.Range = V; });

		Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SBox).Visibility(ShownWhen(IsOption))
			[
				NameList(LOCTEXT("OptionHidesDetails", "Hides these details"), LOCTEXT("OptionHidesDetailsTip", "Names of fixed details (up to 8, separated by commas) that hide while this option is fitted, such as the iron sight under a scope."),
					[](FMantleWeaponSourceAttachment& A) -> TArray<FString>& { return A.HideAttachments; })
			]
		];
		Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SBox).Visibility(ShownWhen(IsOption))
			[
				NameList(LOCTEXT("OptionHidesBones", "Hides these model bones"), LOCTEXT("OptionHidesBonesTip", "Bones of the weapon model (up to 8, separated by commas) that hide while this option is fitted, such as its own magazine under a drum."),
					[](FMantleWeaponSourceAttachment& A) -> TArray<FString>& { return A.HideBones; })
			]
		];

		// Sight.
		Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SBox).Visibility(ShownWhen([SlotIs] { return SlotIs(EMantleWeaponSourceSlot::Sight); }))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeRow(LOCTEXT("SightAim", "Aim point (cm)"), LOCTEXT("SightAimTip", "Where the line of sight is while this sight is fitted, from the detail's own place."),
						MakeVectorControl(
							[Attachment] { const FMantleWeaponSourceAttachment* A = Attachment(); return A ? A->SightAim.GetLocation() : FVector::ZeroVector; },
							[Attachment](const FVector& V) { if (FMantleWeaponSourceAttachment* A = Attachment()) A->SightAim.SetLocation(V); },
							-1000.f, 1000.f, 0.5f))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Spin(LOCTEXT("SightZoom", "Zoom"), LOCTEXT("SightZoomTip", "1 is no zoom; 4 is a 4x scope. The aim view narrows by this much."), 1.f, 12.f, 0.1f,
						[](const FMantleWeaponSourceAttachment& A) { return A.SightZoom; }, [](FMantleWeaponSourceAttachment& A, float V) { A.SightZoom = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Check(LOCTEXT("SightOwnDistance", "Set how far in front of the eye the sight sits"), [](const FMantleWeaponSourceAttachment& A) { return A.bHasSightDistance; },
						[](FMantleWeaponSourceAttachment& A, bool V) { A.bHasSightDistance = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Spin(LOCTEXT("SightDistance", "Sight distance (cm)"), LOCTEXT("SightDistanceTip", "How far in front of the eye the sight is held while aiming."), 0.f, 100.f, 0.5f,
						[](const FMantleWeaponSourceAttachment& A) { return A.SightDistance; }, [](FMantleWeaponSourceAttachment& A, float V) { A.SightDistance = V; })
				]
			]
		];

		// Muzzle.
		Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SBox).Visibility(ShownWhen([SlotIs] { return SlotIs(EMantleWeaponSourceSlot::Muzzle); }))
			[
				Check(LOCTEXT("MuzzleSuppressed", "Suppressed: the shot plays the suppressed sound"), [](const FMantleWeaponSourceAttachment& A) { return A.bSuppressed; },
					[](FMantleWeaponSourceAttachment& A, bool V) { A.bSuppressed = V; })
			]
		];

		// Light.
		Box->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SBox).Visibility(ShownWhen([SlotIs] { return SlotIs(EMantleWeaponSourceSlot::Light); }))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					Check(LOCTEXT("LightFlashlight", "Flashlight"), [](const FMantleWeaponSourceAttachment& A) { return A.bFlashlight; }, [](FMantleWeaponSourceAttachment& A, bool V) { A.bFlashlight = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					ColorRow(LOCTEXT("FlashlightColor", "Flashlight color"), [](const FMantleWeaponSourceAttachment& A) { return A.FlashlightColor; }, [](FMantleWeaponSourceAttachment& A, FColor V) { A.FlashlightColor = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Spin(LOCTEXT("FlashlightBrightness", "Flashlight brightness"), LOCTEXT("FlashlightBrightnessTip", "0.1 to 4. 1 is an ordinary flashlight."), 0.1f, 4.f, 0.05f,
						[](const FMantleWeaponSourceAttachment& A) { return A.FlashlightBrightness; }, [](FMantleWeaponSourceAttachment& A, float V) { A.FlashlightBrightness = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Spin(LOCTEXT("FlashlightRange", "Flashlight reach (cm)"), LOCTEXT("FlashlightRangeTip", "500 to 5000."), 500.f, 5000.f, 50.f,
						[](const FMantleWeaponSourceAttachment& A) { return A.FlashlightRange; }, [](FMantleWeaponSourceAttachment& A, float V) { A.FlashlightRange = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Spin(LOCTEXT("FlashlightCone", "Flashlight beam width (°)"), LOCTEXT("FlashlightConeTip", "10 to 60."), 10.f, 60.f, 1.f,
						[](const FMantleWeaponSourceAttachment& A) { return A.FlashlightConeDegrees; }, [](FMantleWeaponSourceAttachment& A, float V) { A.FlashlightConeDegrees = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Check(LOCTEXT("LightLaser", "Laser"), [](const FMantleWeaponSourceAttachment& A) { return A.bLaser; }, [](FMantleWeaponSourceAttachment& A, bool V) { A.bLaser = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					ColorRow(LOCTEXT("LaserColor", "Laser color"), [](const FMantleWeaponSourceAttachment& A) { return A.LaserColor; }, [](FMantleWeaponSourceAttachment& A, FColor V) { A.LaserColor = V; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Spin(LOCTEXT("LaserRange", "Laser reach (cm)"), LOCTEXT("LaserRangeTip", "100 to 10000."), 100.f, 10000.f, 100.f,
						[](const FMantleWeaponSourceAttachment& A) { return A.LaserRange; }, [](FMantleWeaponSourceAttachment& A, float V) { A.LaserRange = V; })
				]
			]
		];
		return Box;
	}

	void CopySourceProperties(const UMantleWeaponSource& Source, UMantleWeaponSource& Destination)
	{
		for (TFieldIterator<FProperty> Property(UMantleWeaponSource::StaticClass(), EFieldIteratorFlags::ExcludeSuper); Property; ++Property)
		{
			Property->CopyCompleteValue_InContainer(&Destination, &Source);
		}
	}
}

void FMantleWeaponBuilderPanel::RegisterTab()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateStatic(&MantleWeaponBuilderPanelPrivate::SpawnWeaponBuilderTab))
		.SetDisplayName(LOCTEXT("TabTitle", "Build an item"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Turn a 3D model into an item players can use: a weapon, a consumable or a usable item."))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
}

void FMantleWeaponBuilderPanel::UnregisterTab()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
	}
}

void FMantleWeaponBuilderPanel::TryInvokeTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(TabName);
}

// ---------------------------------------------------------------------------------------------------------------------
// The window.

void SMantleWeaponBuilder::Construct(const FArguments& InArgs)
{
	using namespace MantleWeaponBuilderLogic;
	Working.Reset(NewObject<UMantleWeaponSource>(GetTransientPackage()));
	Working->Hold = EMantleWeaponHold::Rifle;
	Working->DisplayName = DefaultName(Working->Hold);
	Working->Tuning = DefaultTuning(Working->Hold);
	SourceBaselineSignature = EditSignature(*Working);
	Kind = MakeShared<FMantleWeaponBuilderKind>(ToFitHold(Working->Hold));
	ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SMantleWeaponBuilder::OnObjectPropertyChanged);

	SAssignNew(Flow, SMantleBuilderFlow)
		.Steps(MakeSteps())
		.FinishLabel(LOCTEXT("CreateItem", "Create item"))
		.OnFinish(FSimpleDelegate::CreateSP(this, &SMantleWeaponBuilder::Create));

	ChildSlot
	[
		Flow.ToSharedRef()
	];
}

SMantleWeaponBuilder::~SMantleWeaponBuilder()
{
	if (ObjectPropertyChangedHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
	}
}

TArray<FMantleBuilderStep> SMantleWeaponBuilder::MakeSteps()
{
	TArray<FMantleBuilderStep> Steps;
	StepsType = MantleWeaponBuilderLogic::ItemTypeOf(Working->Hold);
	const bool bWeapon = StepsType == MantleWeaponBuilderLogic::EItemType::Weapon;
	const bool bUsableItem = StepsType == MantleWeaponBuilderLogic::EItemType::Item;

	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepType", "What kind of item?");
		Step.Help = LOCTEXT("StepTypeHelp", "Pick what you are making and give it a name. The next screens are the ones that kind of item needs.");
		Step.MakeContent = [this] { return MakeTypeStep(); };
		Step.CanContinue = [this](FText& OutWhyNot)
		{
			if (Working->DisplayName.TrimStartAndEnd().IsEmpty())
			{
				OutWhyNot = LOCTEXT("NeedName", "Give your item a name first.");
				return false;
			}
			return true;
		};
	}
	if (bWeapon)
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepKind", "What kind of weapon?");
		Step.Help = LOCTEXT("StepKindHelp", "Pick the closest match. This decides how the character holds your weapon.");
		Step.MakeContent = [this] { return MakeKindStep(); };
	}
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepModel", "Choose the 3D model");
		Step.Help = LOCTEXT("StepModelHelp", "Pick the model you imported. Every item needs a 3D model.");
		Step.MakeContent = [this] { return MakeModelStep(); };
		Step.CanContinue = [this](FText& OutWhyNot)
		{
			if (Working->Model.IsNull())
			{
				OutWhyNot = MantleWeaponBuilderLogic::MissingModelMessage(Working->Hold);
				return false;
			}
			return true;
		};
	}
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepSize", "Size and direction");
		Step.Help = LOCTEXT("StepSizeHelp", "Check that the model is the right size and faces the right direction. The gray figure shows how it fits beside a character.");
		Step.OnEnter = [this] { Refit(); };
		Step.MakeContent = [this] { return MakeSizeStep(); };
	}
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepPoints", "Place hands and action points");
		Step.Help = bWeapon
			? LOCTEXT("StepPointsHelp", "Choose a point in the list, then drag it in the picture onto the right place on your model. Hand points mark the middle of each palm. Other points mark where an aim, shot, swing, cast, arrow or shield action starts.")
			: LOCTEXT("StepGripHelp", "Choose the point in the list, then drag it in the picture to where the middle of the palm holds your model.");
		Step.OnEnter = [this] { Refit(); };
		Step.MakeContent = [this] { return MakePointsStep(); };
		Step.CanContinue = [this](FText& OutWhyNot) { return HasAllRequiredPoints(OutWhyNot); };
	}
	if (bUsableItem)
	{
		// A usable item has no attack or effect of its own: only the strike every item without its own melee has.
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepStrike", "Melee strike");
		Step.Help = LOCTEXT("StepStrikeHelp", "The Melee key strikes with this item in the hand. The settings start with the usual values; change them if you like.");
		Step.MakeContent = [this]
		{
			return SNew(SScrollBox)
				+ SScrollBox::Slot().Padding(0.f, 6.f)
				[
					MakeStrikeRows()
				];
		};
	}
	else
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = bWeapon ? LOCTEXT("StepTuning", "Attack and effect") : LOCTEXT("StepUse", "Use and effect");
		Step.Help = bWeapon
			? LOCTEXT("StepTuningHelp", "These settings start with sensible values for this kind of weapon. Change them if you like; each number stays inside its allowed range.")
			: LOCTEXT("StepUseHelp", "What using it does. The settings start with sensible values; change them if you like.");
		Step.MakeContent = [this] { return MakeTuningStep(); };
	}
	if (bWeapon)
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepPartsSound", "Parts and sound");
		Step.Help = LOCTEXT("StepPartsSoundHelp", "Add moving magazine, round or arrow pieces, fixed details and sounds. Each choice is saved with this weapon.");
		Step.MakeContent = [this] { return MakePartsAndSoundStep(); };
	}
	else
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepAnimations", "Animations");
		Step.Help = LOCTEXT("StepAnimationsHelp", "Every slot is optional: an empty one plays Mantle's own animation. Press Play to see a clip as players will.");
		Step.MakeContent = [this] { return MakeAnimationsStep(); };
		Step.CanContinue = [this](FText& OutWhyNot)
		{
			OutWhyNot = FText::FromString(ClipProblems);
			return ClipProblems.IsEmpty();
		};
	}
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = FMantleThumbnailText::Heading();
		Step.Help = LOCTEXT("StepThumbnailHelp", "The picture of this item in the library. Mantle takes one for you; you can choose the angle or use your own picture.");
		Step.MakeContent = [this] { return MakeThumbnailStep(); };
	}
	{
		FMantleBuilderStep& Step = Steps.AddDefaulted_GetRef();
		Step.Title = LOCTEXT("StepCreate", "Create");
		Step.Help = LOCTEXT("StepCreateHelp", "This is what you chose. Press Create item to save it. You can go back to any step first.");
		Step.MakeContent = [this] { return MakeCreateStep(); };
	}
	return Steps;
}

// ---------------------------------------------------------------------------------------------------------------------
// State.

UObject* SMantleWeaponBuilder::LoadModel() const
{
	return Working->Model.IsNull() ? nullptr : Working->Model.LoadSynchronous();
}

float SMantleWeaponBuilder::ModelLengthCm() const
{
	const UObject* Model = Working->Model.IsNull() ? nullptr : Working->Model.Get();
	double Longest = 0.0;
	if (const UStaticMesh* Static = Cast<UStaticMesh>(Model))
	{
		Longest = Static->GetBounds().BoxExtent.GetMax() * 2.0;
	}
	else if (const USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Model))
	{
		Longest = Skeletal->GetBounds().BoxExtent.GetMax() * 2.0;
	}
	return static_cast<float>(Longest * Working->FitScale);
}

void SMantleWeaponBuilder::SetHold(EMantleWeaponHold Hold)
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderPanelPrivate;
	if (!IsHoldAvailable(Hold) || Working->Hold == Hold)
	{
		return;
	}
	Working->Hold = Hold;
	if (ItemTypeOf(Hold) == EItemType::Weapon)
	{
		LastWeaponHold = Hold;
	}
	if (!TakesClips(Hold))
	{
		// A weapon keeps Mantle's animations: clips picked for another kind of item do not follow it (the document refuses them).
		Working->ClipHold.Reset();
		Working->ClipUse.Reset();
		Working->ClipEquip.Reset();
		Working->ClipPutAway.Reset();
	}
	Kind->SetHold(ToFitHold(Hold));
	TSet<FName> ValidPointRoles;
	for (const FMantleBuilderPointRole& Role : Kind->GetRoles())
	{
		ValidPointRoles.Add(Role.Role);
	}
	Working->Points.RemoveAll([&ValidPointRoles](const FMantleBuilderPoint& Point) { return !ValidPointRoles.Contains(Point.Role); });
	for (FMantleWeaponSourceAttachment& Attachment : Working->Attachments)
	{
		if (!Attachment.Socket.IsNone() && !ValidPointRoles.Contains(Attachment.Socket))
		{
			Attachment.Socket = NAME_None;
		}
	}
	Working->Tuning = DefaultTuning(Hold);
	Working->Delivery = EMantleWeaponSourceDelivery::Default;
	Working->Resource = EMantleWeaponSourceResource::Default;
	Working->bOverrideTwoHanded = false;
	Working->bTwoHanded = false;
	Working->bOverrideStyle = false;
	Working->Style = HoldInfo(Hold).bHasEffects
		? static_cast<EMantleWeaponSourceStyle>(HoldInfo(Hold).Effects)
		: Hold == EMantleWeaponHold::Staff ? EMantleWeaponSourceStyle::Arcane : EMantleWeaponSourceStyle::Generic;
	Working->EquipStyle = NAME_None;
	Working->DodgeStyle = NAME_None;
	Working->ComboSet = NAME_None;
	Working->Quiver = NAME_None;
	Working->ShootingStyle = NAME_None;
	Working->TapLook = NAME_None;
	Working->HoldLook = NAME_None;
	Working->Stance = NAME_None;
	Working->bOverrideColor = false;
	Working->Color = FColor(40, 110, 160);
	Working->Charge = FMantleWeaponSourceCharge();
	if (HoldInfo(Hold).Charge == EMantleWeaponDocChargeRule::Required)
	{
		Working->Charge.bEnabled = true;
		Working->Charge.bRequired = true;
	}
	Working->bBlock = HoldInfo(Hold).BlockRule == EMantleWeaponDocBlockRule::Required;
	Working->bBreakOnHeavy = true;
	Working->StunSeconds = 1.5f;
	Working->bParry = true;
	Working->ParrySeconds = 0.3f;
	Working->ParryDownSeconds = 0.5f;
	Working->CounterSeconds = 1.f;
	Working->bPlunge = true;
	Working->PlungeMinHeight = 200.f;
	Working->PlungeRadius = 200.f;
	Working->bPowerMove = true;
	Working->PowerCooldownSeconds = 3.f;
	Working->bBash = true;
	Working->BashDamage = 20.f;
	Working->StrikeDamage = 100.f;
	Working->StrikeReach = 350.f;
	Working->StrikeLaunch = 2200.f;
	Working->bOverrideWeakSpots = false;
	Working->WeakSpotBones = { TEXT("head"), TEXT("neck_01"), TEXT("neck_02") };
	Working->BipodSwayScale = 0.25f;
	Working->BipodRecoilScale = 0.5f;
	Working->bShieldThrow = false;
	Working->ShieldThrowRange = 1000.f;
	Working->ShieldThrowDamage = 25.f;
	Working->bStaffMelee = false;
	Working->Extra = NAME_None;
	Working->ExtraCooldownSeconds = -1.f;
	Working->ExtraMaxMass = 300.f;
	Working->bExtraLiftPlayers = true;
	Working->Telekinesis = FMantleWeaponSourceTelekinesis();
	Working->ExtraMaxHeight = 500.f;
	Working->ExtraDurationSeconds = 6.f;
	Working->ExtraRange = 1500.f;
	Working->ExtraLook = NAME_None;
	Working->ExtraHeal = 35.f;
	Working->ExtraDashDistance = 1200.f;
	Working->Projectile = FMantleWeaponSourceProjectile();
	Working->Sweep = FMantleWeaponSourceSweep();
	Working->Beam = FMantleWeaponSourceBeam();
	Working->bSpellsBesideBeam = false;
	Working->Charges = FMantleWeaponSourceCharges();
	Working->BowStringRadiusCm = 1.5f;
	Working->Parts.RemoveAll([Hold](const FMantleWeaponSourcePart& Part)
	{
		return !PartRoleAllowed(Hold, Part.Role);
	});
	if (!bNameEdited)
	{
		Working->DisplayName = DefaultName(Hold);
	}
	RefreshStepsForType();
}

void SMantleWeaponBuilder::SetItemType(MantleWeaponBuilderLogic::EItemType Type)
{
	using namespace MantleWeaponBuilderLogic;
	if (ItemTypeOf(Working->Hold) != Type)
	{
		SetHold(Type == EItemType::Consumable ? EMantleWeaponHold::Consumable : Type == EItemType::Item ? EMantleWeaponHold::Item : LastWeaponHold);
	}
}

void SMantleWeaponBuilder::RefreshStepsForType()
{
	if (Flow.IsValid() && MantleWeaponBuilderLogic::ItemTypeOf(Working->Hold) != StepsType)
	{
		Flow->SetSteps(MakeSteps());
	}
}

void SMantleWeaponBuilder::LoadSourceAsset(UMantleWeaponSource* Source)
{
	using namespace MantleWeaponBuilderLogic;
	if (!Source)
	{
		return;
	}
	if (!IsHoldAvailable(Source->Hold))
	{
		return;
	}

	const FSoftObjectPath ChosenPath(Source);
	if (ChosenPath == SourceAssetPath)
	{
		return;
	}
	if (EditSignature(*Working) != SourceBaselineSignature
		&& FMessageDialog::Open(EAppMsgType::YesNo,
			LOCTEXT("DiscardItemEdits", "This item has changes that have not been created yet. Replace them with the saved item you selected?")) != EAppReturnType::Yes)
	{
		return;
	}

	MantleWeaponBuilderPanelPrivate::CopySourceProperties(*Source, *Working);
	SourceAssetPath = ChosenPath;
	// Treat a saved source as an existing output only when its package and asset name match the
	// path Create would use for its display name. A renamed/copied source must take the normal
	// new-name route so a display-name collision cannot redirect it into another weapon's folder.
	const FString ExpectedPackagePath = SourcePackagePath(Source->DisplayName);
	const FString ExpectedAssetName = FPackageName::GetLongPackageAssetName(ExpectedPackagePath);
	const UPackage* SourcePackage = Cast<UPackage>(Source->GetOutermost());
	const bool bHasOutputIdentity = SourcePackage
		&& SourcePackage->GetName().Equals(ExpectedPackagePath, ESearchCase::IgnoreCase)
		&& Source->GetName().Equals(ExpectedAssetName, ESearchCase::IgnoreCase);
	CreatedSafeName = bHasOutputIdentity ? SafeAssetName(Source->DisplayName) : FString();
	LoadThumbnailChoice(SafeAssetName(Source->DisplayName));
	CreatedSignature.Reset();
	bSelectedAssetEditedSinceCreate = false;
	bNameEdited = true;
	SourceBaselineSignature = EditSignature(*Working);
	Kind->SetHold(ToFitHold(Working->Hold));
	Kind->SetFlipRotation(Working->FlipRotation);
	Kind->SetScaleOverride(Working->bScaleOverridden ? Working->FitScale : 0.f);
	if (ItemTypeOf(Working->Hold) == EItemType::Weapon)
	{
		LastWeaponHold = Working->Hold;
	}
	if (Flow.IsValid())
	{
		if (ItemTypeOf(Working->Hold) != StepsType)
		{
			Flow->SetSteps(MakeSteps());
		}
		else
		{
			Flow->Refresh();
		}
	}
}

void SMantleWeaponBuilder::SetModel(UObject* Model)
{
	Working->Model = Model;
	// A different model starts straight again at its own guessed size; the points follow the merge in Refit.
	Working->FlipRotation = FQuat::Identity;
	Working->bScaleOverridden = false;
	Refit();
}

void SMantleWeaponBuilder::SetFit(float Scale, bool bOverride)
{
	Working->FitScale = Scale;
	Working->bScaleOverridden = bOverride;
	Refit();
}

void SMantleWeaponBuilder::TurnFit(const FQuat& Turn)
{
	Working->FlipRotation = (Turn * Working->FlipRotation).GetNormalized();
	Refit();
	// A quarter turn swings a consumable or a usable item out of the close-up the screen opens with: frame it again, with the figure.
	if (MantleWeaponBuilderLogic::ItemTypeOf(Working->Hold) != MantleWeaponBuilderLogic::EItemType::Weapon)
	{
		if (const TSharedPtr<SMantleBuilderViewport> Viewport = SizeViewport.Pin())
		{
			Viewport->SetMesh(LoadModel());
		}
	}
}

void SMantleWeaponBuilder::Refit()
{
	using namespace MantleWeaponBuilderLogic;
	UObject* Model = LoadModel();
	if (!Model)
	{
		return;
	}
	Kind->SetHold(ToFitHold(Working->Hold));
	Kind->SetFlipRotation(Working->FlipRotation);
	Kind->SetScaleOverride(Working->bScaleOverridden ? Working->FitScale : 0.f);
	const TArray<FMantleBuilderPoint> Guesses = Kind->GuessPoints(Model);
	if (Guesses.Num() > 0)
	{
		Working->Points = MantleBuilderPoints::MergeGuesses(Working->Points, Guesses);
	}
	if (!Working->bScaleOverridden)
	{
		Working->FitScale = Kind->GetLastFit().Scale;
	}
	if (TSharedPtr<SMantleBuilderViewport> Viewport = SizeViewport.Pin())
	{
		Viewport->SetPoints(Working->Points);
	}
	if (TSharedPtr<SMantleBuilderViewport> Viewport = PointViewport.Pin())
	{
		Viewport->SetPoints(Working->Points);
	}
}

TSharedRef<SMantleBuilderViewport> SMantleWeaponBuilder::MakeViewport()
{
	TSharedRef<TWeakPtr<SMantleBuilderViewport>> Self = MakeShared<TWeakPtr<SMantleBuilderViewport>>();
	TSharedRef<SMantleBuilderViewport> Viewport = SNew(SMantleBuilderViewport)
		.Kind(Kind)
		.OnPointsChanged(FSimpleDelegate::CreateLambda([this, Self]
		{
			if (TSharedPtr<SMantleBuilderViewport> Pinned = Self->Pin())
			{
				Working->Points = Pinned->GetPoints();
			}
		}));
	*Self = Viewport;
	Viewport->SetMesh(LoadModel());
	Viewport->SetPoints(Working->Points);
	return Viewport;
}

bool SMantleWeaponBuilder::HasAllRequiredPoints(FText& OutWhyNot) const
{
	for (const FMantleBuilderPointRole& Role : Kind->GetRoles())
	{
		if (Role.bRequired && !MantleBuilderPoints::Find(Working->Points, Role.Role))
		{
			OutWhyNot = FText::Format(LOCTEXT("NeedPoint", "Place the {0} to continue."), Role.Label.ToLower());
			return false;
		}
	}
	return true;
}

bool SMantleWeaponBuilder::IsRoleFlagged(const FMantleBuilderPointRole& Role, const TArray<FText>& Warnings) const
{
	// The kind's warnings are plain sentences that name the point ("The right hand can't reach..."), so match on the label.
	const FString Label = Role.Label.ToString();
	for (const FText& Warning : Warnings)
	{
		if (Warning.ToString().Contains(Label, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

FText SMantleWeaponBuilder::WarningsText() const
{
	const TArray<FText> Warnings = Kind->Check(Working->Points);
	if (Warnings.Num() == 0)
	{
		return FText::GetEmpty();
	}
	FString Out;
	for (const FText& Warning : Warnings)
	{
		Out += (Out.IsEmpty() ? TEXT("- ") : TEXT("\n- ")) + MantleWeaponBuilderLogic::PlainWords(Warning.ToString());
	}
	return FText::FromString(Out);
}

FText SMantleWeaponBuilder::SummaryText() const
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderPanelPrivate;
	const FMantleWeaponTuning& T = Working->Tuning;
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Name: %s"), *Working->DisplayName.TrimStartAndEnd()));
	Lines.Add(FString::Printf(TEXT("%s: %s"), ItemTypeOf(Working->Hold) == EItemType::Weapon ? TEXT("Weapon type") : TEXT("Item type"), *HoldLabel(Working->Hold).ToString()));
	if (Working->Model.IsNull())
	{
		Lines.Add(TEXT("3D model: none selected"));
	}
	else
	{
		Lines.Add(FString::Printf(TEXT("3D model: %s"), *Working->Model.GetAssetName()));
		Lines.Add(FString::Printf(TEXT("Size: %.2f times its imported size; longest side about %.0f cm"), Working->FitScale, ModelLengthCm()));
	}
	Lines.Add(FString::Printf(TEXT("Points placed: %d"), Working->Points.Num()));

	const EMantleWeaponDocDelivery Delivery = EffectiveDelivery(*Working);
	const auto SourceDelivery = static_cast<EMantleWeaponSourceDelivery>(static_cast<uint8>(Delivery) + 1);
	const EMantleWeaponDocResource Resource = EffectiveResource(*Working);
	const auto SourceResource = static_cast<EMantleWeaponSourceResource>(static_cast<uint8>(Resource) + 1);
	if (TakesClips(Working->Hold))
	{
		if (Working->Hold == EMantleWeaponHold::Consumable)
		{
			const FMantleWeaponSourceConsumable& C = Working->Consumable;
			Lines.Add(FString::Printf(TEXT("Used by: %s"), !Working->ClipUse.IsNull() ? TEXT("your own Use animation")
				: C.Style == EMantleWeaponSourceUseStyle::EatDrink ? TEXT("eating or drinking") : TEXT("using it (lift and crush)")));
			if (C.Effect == EMantleWeaponSourceConsumableEffect::Heal)
			{
				Lines.Add(FString::Printf(TEXT("Heals: %.0f%s; uses: %d"), C.Heal, C.HealSeconds > 0.f ? *FString::Printf(TEXT(" over %.1f seconds"), C.HealSeconds) : TEXT(""), C.Uses));
			}
			else if (C.Effect == EMantleWeaponSourceConsumableEffect::None)
			{
				Lines.Add(FString::Printf(TEXT("Effect: none of its own (a script does it); uses: %d"), C.Uses));
			}
			else
			{
				const TCHAR* const What = C.Effect == EMantleWeaponSourceConsumableEffect::Stamina ? TEXT("stamina") : C.Effect == EMantleWeaponSourceConsumableEffect::Hunger ? TEXT("hunger") : TEXT("thirst");
				Lines.Add(FString::Printf(TEXT("Gives %s: %.0f; uses: %d"), What, C.Amount, C.Uses));
			}
			Lines.Add(FString::Printf(TEXT("Use time: %s; wait between uses: %.1f seconds; %s"),
				*FMantleConsumableEffect::UseTimeSummary(*Working), C.CooldownSeconds,
				C.bMoveWhileUsing ? TEXT("can walk while using") : TEXT("stands still while using")));
		}
		else
		{
			Lines.Add(TEXT("Using it: your place's script decides what happens"));
		}
		TArray<FString> Own;
		if (!Working->ClipHold.IsNull()) Own.Add(TEXT("Hold"));
		if (!Working->ClipUse.IsNull()) Own.Add(TEXT("Use"));
		if (!Working->ClipEquip.IsNull()) Own.Add(TEXT("Equip"));
		if (!Working->ClipPutAway.IsNull()) Own.Add(TEXT("Put away"));
		Lines.Add(Own.IsEmpty() ? FString(TEXT("Animations: Mantle's own")) : FString::Printf(TEXT("Your animations: %s"), *FString::Join(Own, TEXT(", "))));
		return FText::FromString(FString::Join(Lines, TEXT("\n")));
	}
	Lines.Add(FString::Printf(TEXT("Attack: %s; resource: %s"), *DeliveryLabel(SourceDelivery, IsFirearm(Working->Hold)).ToString(), *ResourceLabel(SourceResource).ToString()));
	Lines.Add(FString::Printf(TEXT("Damage: %.0f; attack rate: %.1f per second"), T.Damage, T.ShotsPerSecond));
	if (Resource == EMantleWeaponDocResource::Magazine || Resource == EMantleWeaponDocResource::Quiver)
	{
		Lines.Add(FString::Printf(TEXT("Ready: %d; extra: %d; loading time: %.1f seconds"), T.MagazineSize, T.SpareAmmo, T.ReloadSeconds));
	}
	if (Resource == EMantleWeaponDocResource::Charges)
	{
		Lines.Add(FString::Printf(TEXT("Charges: %d; one comes back every %.1f seconds"), Working->Charges.Count, Working->Charges.RefillSeconds));
	}
	if (Delivery == EMantleWeaponDocDelivery::Beam)
	{
		Lines.Add(FString::Printf(TEXT("Beam: %.0f damage per second; %.1f seconds maximum; %.0f cm wide"), Working->Beam.DamagePerSecond, Working->Beam.MaxSeconds, Working->Beam.Radius * 2.f));
		if (Working->Beam.Range > 0.f)
		{
			Lines.Add(FString::Printf(TEXT("Beam reach: %.0f cm"), Working->Beam.Range));
		}
	}
	const bool bSpellsBesideBeam = Working->Hold == EMantleWeaponHold::Staff && Delivery == EMantleWeaponDocDelivery::Beam && Working->bSpellsBesideBeam;
	if (bSpellsBesideBeam)
	{
		Lines.Add(TEXT("Also throws spells: a tap casts, holding the button is the beam; aim to cast aimed, and aim and hold to charge"));
	}
	if (Delivery == EMantleWeaponDocDelivery::Projectile || bSpellsBesideBeam)
	{
		Lines.Add(FString::Printf(TEXT("Projectile speed: %.0f cm/s; gravity: %.1f"), Working->Projectile.Speed, Working->Projectile.Gravity));
		if (Working->Hold == EMantleWeaponHold::Throwable && Working->Projectile.BlastRadius > 0.f)
		{
			Lines.Add(FString::Printf(TEXT("Explodes after %.1f seconds, %.0f cm wide"), Working->Projectile.FuseSeconds, Working->Projectile.BlastRadius * 2.f));
		}
		if (Working->Hold == EMantleWeaponHold::Throwable && Working->Projectile.LingerSeconds > 0.f && Working->Projectile.BlastRadius <= 0.f)
		{
			Lines.Add(FString::Printf(TEXT("Leaves fire for %.1f seconds, %.0f cm wide, %.0f damage per second"), Working->Projectile.LingerSeconds,
				Working->Projectile.LingerRadius * 2.f, Working->Projectile.LingerDamagePerSecond));
		}
		if (!Working->Projectile.Model.IsNull() && !HoldInfo(Working->Hold).Actions.Contains(EMantleWeaponDocAction::Throw))
		{
			Lines.Add(FString::Printf(TEXT("Round or arrow model: %s"), *Working->Projectile.Model.GetAssetName()));
		}
	}
	if (Working->Charge.bEnabled || HoldInfo(Working->Hold).Charge == EMantleWeaponDocChargeRule::Required)
	{
		Lines.Add(FString::Printf(TEXT("Charge: %.1f seconds%s"), Working->Charge.Seconds, Working->Charge.bRequired ? TEXT(" (required)") : TEXT("")));
	}
	if (Working->bBlock || HoldInfo(Working->Hold).BlockRule == EMantleWeaponDocBlockRule::Required)
	{
		Lines.Add(FString::Printf(TEXT("Blocking: on%s"), Working->bBreakOnHeavy ? TEXT("; heavy attacks break a guard") : TEXT("")));
		if (Working->bBreakOnHeavy)
		{
			Lines.Add(Working->StunSeconds > 0.f ? FString::Printf(TEXT("Broken guard: stuns for %.1f seconds"), Working->StunSeconds) : FString(TEXT("Broken guard: no stun")));
		}
		if (!Working->bParry) Lines.Add(TEXT("Parry: off"));
	}
	if (Working->bOverrideStyle) Lines.Add(FString::Printf(TEXT("Effect style: %s"), *StyleLabel(Working->Style).ToString()));
	if (!Working->DodgeStyle.IsNone()) Lines.Add(FString::Printf(TEXT("Dodge: %s"), *DodgeStyleLabel(Working->DodgeStyle.ToString()).ToString()));
	if (!Working->ComboSet.IsNone()) Lines.Add(FString::Printf(TEXT("Combo: %s"), *ComboSetLabel(Working->ComboSet.ToString()).ToString()));
	if (HoldInfo(Working->Hold).bHasPlunge && !Working->bPlunge) Lines.Add(TEXT("Plunging attack: off"));
	if (MantleWeaponBuilderLogic::HasPowerMove(*Working) && !Working->bPowerMove) Lines.Add(TEXT("Power move: off"));
	if (HoldInfo(Working->Hold).bHasBash && !Working->bBash) Lines.Add(TEXT("Bash: off"));
	if (Working->bOverrideWeakSpots && MantleWeaponBuilderLogic::CanHeadshot(*Working)) Lines.Add(Working->WeakSpotBones.IsEmpty() ? TEXT("Headshots: off") : TEXT("Headshots: your own choice"));
	if (HoldInfo(Working->Hold).bHasShieldThrow && Working->bShieldThrow) Lines.Add(TEXT("Throw: on"));
	if (HoldInfo(Working->Hold).bHasStaffMelee && Working->bStaffMelee && !MantleWeaponBuilderLogic::IsBattleMage(*Working)) Lines.Add(TEXT("Staff melee: on"));
	if (HoldInfo(Working->Hold).bHasExtra && !Working->Extra.IsNone()) Lines.Add(FString::Printf(TEXT("Extra on Q: %s"), *Working->Extra.ToString()));
	if (!Working->Quiver.IsNone()) Lines.Add(FString::Printf(TEXT("Quiver: %s"), *QuiverLabel(Working->Quiver.ToString()).ToString()));
	if (!Working->ShootingStyle.IsNone()) Lines.Add(FString::Printf(TEXT("Shooting style: %s"), *ShootingStyleLabel(Working->ShootingStyle.ToString()).ToString()));
	if (!Working->TapLook.IsNone()) Lines.Add(FString::Printf(TEXT("Tap: %s"), *TapLookLabel(Working->TapLook.ToString()).ToString()));
	if (!Working->HoldLook.IsNone()) Lines.Add(FString::Printf(TEXT("Hold: %s"), *HoldLookLabel(Working->HoldLook.ToString()).ToString()));
	if (!Working->Stance.IsNone()) Lines.Add(FString::Printf(TEXT("Stance: %s"), *StanceLabel(Working->Stance.ToString()).ToString()));
	if (Working->Parts.Num() > 0) Lines.Add(FString::Printf(TEXT("Moving parts: %d"), Working->Parts.Num()));
	if (HoldInfo(Working->Hold).bHasBipod && Working->Attachments.ContainsByPredicate([](const FMantleWeaponSourceAttachment& A)
	{
		return A.Slot == EMantleWeaponSourceSlot::Fixed && A.BipodPart == EMantleWeaponSourceBipodPart::Deployed;
	}))
	{
		Lines.Add(TEXT("Bipod: on"));
	}
	if (Working->Attachments.Num() > 0) Lines.Add(FString::Printf(TEXT("Fixed details: %d"), Working->Attachments.Num()));
	if (!Working->FireSound.IsNull() || !Working->FireSuppressedSound.IsNull()) Lines.Add(TEXT("Custom sound: set"));
	return FText::FromString(FString::Join(Lines, TEXT("\n")));
}

// ---------------------------------------------------------------------------------------------------------------------
// Steps.

TSharedRef<SWidget> SMantleWeaponBuilder::MakeHoldCard(EMantleWeaponHold Hold)
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderPanelPrivate;
	const bool bAvailable = IsHoldAvailable(Hold);
	return SNew(SBox)
		.WidthOverride(190.f)
		.HeightOverride(110.f)
		.Padding(FMargin(0.f, 0.f, 8.f, 8.f))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([this, Hold]
			{
				return FSlateColor(Working->Hold == Hold ? FLinearColor(0.10f, 0.40f, 0.80f) : FLinearColor(0.10f, 0.10f, 0.10f));
			})
			.Padding(2.f)
			[
				SNew(SButton)
				.IsEnabled(bAvailable)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.OnClicked_Lambda([this, Hold]
				{
					SetHold(Hold);
					return FReply::Handled();
				})
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
						.Text(HoldLabel(Hold))
					]
					+ SVerticalBox::Slot().FillHeight(1.f).Padding(0.f, 4.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(bAvailable ? BuilderHoldBlurb(Hold) : LOCTEXT("ComingSoon", "Coming soon"))
					]
				]
			]
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeTypeCard(MantleWeaponBuilderLogic::EItemType Type)
{
	using namespace MantleWeaponBuilderLogic;
	const FText Title = Type == EItemType::Weapon ? LOCTEXT("TypeWeapon", "Weapon")
		: Type == EItemType::Consumable ? LOCTEXT("TypeConsumable", "Consumable") : LOCTEXT("TypeItem", "Usable item");
	const FText Blurb = Type == EItemType::Weapon
		? LOCTEXT("TypeWeaponBlurb", "A gun, bow, blade, staff, shield or throwable. It attacks and plays Mantle's own animations.")
		: Type == EItemType::Consumable
		? LOCTEXT("TypeConsumableBlurb", "A potion, medkit or snack that is used up. It can have an effect and bring your own animations.")
		: LOCTEXT("TypeItemBlurb", "Anything else the character holds and uses. Your place's script decides what using it does. It can bring your own animations.");
	return SNew(SBox)
		.WidthOverride(250.f)
		.HeightOverride(110.f)
		.Padding(FMargin(0.f, 0.f, 8.f, 8.f))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([this, Type]
			{
				return FSlateColor(ItemTypeOf(Working->Hold) == Type ? FLinearColor(0.10f, 0.40f, 0.80f) : FLinearColor(0.10f, 0.10f, 0.10f));
			})
			.Padding(2.f)
			[
				SNew(SButton)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.OnClicked_Lambda([this, Type]
				{
					SetItemType(Type);
					return FReply::Handled();
				})
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
						.Text(Title)
					]
					+ SVerticalBox::Slot().FillHeight(1.f).Padding(0.f, 4.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(Blurb)
					]
				]
			]
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeTypeStep()
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderPanelPrivate;
	TSharedRef<SWrapBox> Cards = SNew(SWrapBox).UseAllottedSize(true);
	for (const EItemType Type : { EItemType::Weapon, EItemType::Consumable, EItemType::Item })
	{
		Cards->AddSlot()[MakeTypeCard(Type)];
	}

	return SNew(SScrollBox)
		+ SScrollBox::Slot().Padding(0.f, 0.f, 0.f, 12.f)
		[
			MakeRow(LOCTEXT("OpenSavedItem", "Open a saved item to edit"),
				LOCTEXT("OpenSavedItemTip", "Choose an item you made earlier to reopen its saved points, size, settings, details, sounds and animations."),
				SNew(SObjectPropertyEntryBox)
					.AllowedClass(UMantleWeaponSource::StaticClass())
					.DisplayThumbnail(false)
					.AllowClear(false)
					.ObjectPath_Lambda([this] { return SourceAssetPath.ToString(); })
					.OnShouldFilterAsset_Lambda([](const FAssetData& Asset)
					{
						const FString PackagePath = Asset.PackagePath.ToString();
						return !PackagePath.StartsWith(TEXT("/Game/MantleWeapons/"), ESearchCase::IgnoreCase);
					})
					.OnObjectChanged_Lambda([this](const FAssetData& Asset)
					{
						if (UMantleWeaponSource* Source = Cast<UMantleWeaponSource>(Asset.GetAsset()))
						{
							LoadSourceAsset(Source);
						}
					}))
		]
		+ SScrollBox::Slot()
		[
			Cards
		]
		+ SScrollBox::Slot().Padding(0.f, 12.f, 0.f, 0.f)
		[
			MakeRow(LOCTEXT("NameLabel", "Name your item"), LOCTEXT("NameTip", "Players see this name."),
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("NameHint", "Name your item"))
				.Text_Lambda([this] { return FText::FromString(Working->DisplayName); })
				.OnTextChanged_Lambda([this](const FText& NewText)
				{
					Working->DisplayName = NewText.ToString();
					bNameEdited = true;
				}))
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeKindStep()
{
	TSharedRef<SWrapBox> Cards = SNew(SWrapBox).UseAllottedSize(true);
	// The guns first, then the rest.
	const EMantleWeaponHold Order[] = {
		EMantleWeaponHold::Pistol, EMantleWeaponHold::Rifle,
		EMantleWeaponHold::Revolver, EMantleWeaponHold::Smg, EMantleWeaponHold::Dmr,
		EMantleWeaponHold::PumpShotgun, EMantleWeaponHold::BoltSniper, EMantleWeaponHold::Lmg,
		EMantleWeaponHold::Melee1h, EMantleWeaponHold::Melee2h, EMantleWeaponHold::Spear, EMantleWeaponHold::Staff,
		EMantleWeaponHold::Bow, EMantleWeaponHold::Unarmed, EMantleWeaponHold::Shield, EMantleWeaponHold::Throwable, };
	for (const EMantleWeaponHold Hold : Order)
	{
		Cards->AddSlot()[MakeHoldCard(Hold)];
	}

	return SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			Cards
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeAnimationsStep()
{
	using namespace MantleWeaponBuilderPanelPrivate;
	ClipsModel = FMantleItemClips::MakeModel();
	FMantleItemClips::ReadSource(*ClipsModel, *Working);
	// The item in the preview's hand, where the game holds it, placed anew for each body the preview shows.
	PreviewedItem.Reset(LoadModel());
	ClipsModel->HeldItem = FMantleItemClips::HeldItem(*Working, PreviewedItem.Get(), ClipsModel->PreviewMesh.Get());
	ClipPreviewError.Reset();
	// Checked when the screen opens and after each pick, not every frame the Next button asks.
	ClipProblems = FMantleItemClips::Problems(*ClipsModel);
	ClipEffectLine = FMantleConsumableEffect::Line(*Working);
	ClipsModel->OnChanged.BindSPLambda(this, [this]
	{
		FMantleItemClips::WriteSource(*ClipsModel, *Working);
		ClipProblems = FMantleItemClips::Problems(*ClipsModel);
		ClipEffectLine = FMantleConsumableEffect::Line(*Working);
		ClipPreviewError.Reset();
		// The screen draws again on its own body.
		ClipsModel->HeldItem = FMantleItemClips::HeldItem(*Working, PreviewedItem.Get(), ClipsModel->PreviewMesh.Get());
	});
	ClipsModel->PreviewAs = [this](UAnimSequence* Clip, USkeletalMesh*& InOutBody) -> UAnimationAsset*
	{
		UAnimationAsset* Shown = FMantleItemClips::MakePreview(Clip, InOutBody, PreviewedClip, ClipPreviewError);
		ClipsModel->HeldItem = FMantleItemClips::HeldItem(*Working, PreviewedItem.Get(), InOutBody);
		return Shown;
	};
	const TSharedRef<SMantleClipSlots> Slots = SNew(SMantleClipSlots).Model(ClipsModel);
	ClipsView = Slots;
	return SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			Slots
		]
		+ SScrollBox::Slot().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Visibility_Lambda([this] { return ClipEffectLine.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.Text_Lambda([this] { return ClipEffectLine; })
		]
		+ SScrollBox::Slot().Padding(0.f, 6.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor(WarnColor()))
			.Text_Lambda([this] { return FText::FromString(ClipPreviewError); })
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeModelStep()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)
		[
			SNew(SObjectPropertyEntryBox)
			.AllowedClass(UObject::StaticClass())
			.DisplayThumbnail(true)
			.ThumbnailPool(UThumbnailManager::Get().GetSharedThumbnailPool())
			.AllowClear(true)
			.ObjectPath_Lambda([this] { return Working->Model.ToSoftObjectPath().ToString(); })
			.OnShouldFilterAsset_Lambda([](const FAssetData& Asset)
			{
				// True hides the asset: only 3D models show.
				return Asset.AssetClassPath != UStaticMesh::StaticClass()->GetClassPathName()
					&& Asset.AssetClassPath != USkeletalMesh::StaticClass()->GetClassPathName();
			})
			.OnObjectChanged_Lambda([this](const FAssetData& Asset)
			{
				SetModel(Asset.GetAsset());
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text_Lambda([this]
			{
				return LOCTEXT("ModelHint", "Click the box and pick your model from the list, or drag it in from your project's files.");
			})
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeSizeStep()
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderPanelPrivate;
	Kind->SetShowAiming(false);
	if (!LoadModel())
	{
		return SNew(SBorder)
			.Padding(18.f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text(LOCTEXT("SizeNeedsModel", "Choose the 3D model on the previous page first; its size is set from the model."))
			];
	}
	TSharedRef<SMantleBuilderViewport> Viewport = MakeViewport();
	Viewport->SetShowOverlay(false);
	SizeViewport = Viewport;

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SNew(SBox).MinDesiredHeight(240.f)
			[
				Viewport
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text_Lambda([this] { return FText::FromString(FriendlyFitWords(Kind->GetLastFit().ScaleReason)); })
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					SNew(STextBlock)
					.Text_Lambda([this]
					{
						return FText::Format(LOCTEXT("LengthNow", "The longest side of this model is about {0} cm."), FText::AsNumber(FMath::RoundToInt(ModelLengthCm())));
					})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeRow(LOCTEXT("SizeLabel", "Model size (1 = as imported)"), LOCTEXT("SizeTip", "Makes the model bigger or smaller. The gray figure shows how it fits beside a character."),
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.f)
						[
							SNew(SSpinBox<float>)
							.MinValue(0.01f)
							.MaxValue(100.f)
							.MinSliderValue(0.01f)
							.MaxSliderValue(100.f)
							.SliderExponent(6.f)
							.Delta(0.01f)
							.MinFractionalDigits(2)
							.MaxFractionalDigits(3)
							.Value_Lambda([this] { return Working->FitScale; })
							.OnValueChanged_Lambda([this](float Value)
							{
								// While dragging only the number moves; the fit is redone when the drag ends.
								Working->FitScale = Value;
								Working->bScaleOverridden = true;
							})
							.OnEndSliderMovement_Lambda([this](float Value) { SetFit(Value, true); })
							.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { SetFit(Value, true); })
						])
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(SButton)
						.Text(LOCTEXT("ResetSize", "Reset size"))
						.ToolTipText(LOCTEXT("ResetSizeTip", "Go back to the size we guessed."))
						.IsEnabled_Lambda([this] { return Working->bScaleOverridden; })
						.OnClicked_Lambda([this]
						{
							Working->bScaleOverridden = false;
							Refit();
							return FReply::Handled();
						})
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						// A consumable and a usable item may stand any way round; a weapon's fit only ever gets front or top wrong.
						SNew(SBox)
						.Visibility_Lambda([this] { return MantleWeaponBuilderLogic::ItemTypeOf(Working->Hold) != MantleWeaponBuilderLogic::EItemType::Weapon ? EVisibility::Visible : EVisibility::Collapsed; })
						[
							MakeQuarterTurnButtons()
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(SButton)
						.Visibility_Lambda([this] { return MantleWeaponBuilderLogic::ItemTypeOf(Working->Hold) == MantleWeaponBuilderLogic::EItemType::Weapon ? EVisibility::Visible : EVisibility::Collapsed; })
						.Text(LOCTEXT("FlipFrontBack", "Flip front and back"))
						.ToolTipText(LOCTEXT("FlipFrontBackTip", "Turn the model around if its front and back face the wrong way for this hold."))
						.OnClicked_Lambda([this]
						{
							// A half turn about the weapon's up direction.
							TurnFit(FQuat(FVector::UpVector, UE_PI));
							return FReply::Handled();
						})
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.Visibility_Lambda([this] { return MantleWeaponBuilderLogic::ItemTypeOf(Working->Hold) == MantleWeaponBuilderLogic::EItemType::Weapon ? EVisibility::Visible : EVisibility::Collapsed; })
						.Text(LOCTEXT("TurnUpsideDown", "Turn upside down"))
						.ToolTipText(LOCTEXT("TurnUpsideDownTip", "Turn the model over if its grip points away from the hand."))
						.OnClicked_Lambda([this]
						{
							// A half turn about the barrel.
							TurnFit(FQuat(FVector::ForwardVector, UE_PI));
							return FReply::Handled();
						})
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([this] { return Kind->GetLastFit().bOutsideTypicalRange && !Kind->GetLastFit().Suggestion.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity(WarnColor())
						.Text_Lambda([this] { return FText::FromString(FriendlyFitWords(Kind->GetLastFit().Suggestion)); })
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(8.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.Visibility_Lambda([this]
						{
							return AvailableHoldNamedIn(Kind->GetLastFit().Suggestion, Working->Hold).IsSet() ? EVisibility::Visible : EVisibility::Collapsed;
						})
						.Text_Lambda([this]
						{
							const TOptional<EMantleWeaponHold> Named = AvailableHoldNamedIn(Kind->GetLastFit().Suggestion, Working->Hold);
							return Named.IsSet() ? FText::Format(LOCTEXT("SwitchTo", "Switch to {0}"), HoldLabel(Named.GetValue())) : FText::GetEmpty();
						})
						.OnClicked_Lambda([this]
						{
							const TOptional<EMantleWeaponHold> Named = AvailableHoldNamedIn(Kind->GetLastFit().Suggestion, Working->Hold);
							if (Named.IsSet())
							{
								SetHold(Named.GetValue());
								Refit();
							}
							return FReply::Handled();
						})
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text_Lambda([this]
					{
						FString Out;
						for (const FString& Note : Kind->GetLastFit().Notes)
						{
							Out += (Out.IsEmpty() ? TEXT("- ") : TEXT("\n- ")) + FriendlyFitWords(Note);
						}
						return FText::FromString(Out);
					})
				]
			]
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeQuarterTurnButtons()
{
	using namespace MantleWeaponBuilderLogic;
	auto Button = [this](const FText& Label, const FText& Tip, const EQuarterTurn Turn) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.Text(Label)
			.ToolTipText(Tip)
			.OnClicked_Lambda([this, Turn]
			{
				TurnFit(QuarterTurn(Turn));
				return FReply::Handled();
			});
	};
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
		[
			Button(LOCTEXT("TurnAround", "Turn around"), LOCTEXT("TurnAroundTip", "Turn the model a quarter turn about its up direction."), EQuarterTurn::Around)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
		[
			Button(LOCTEXT("TipForward", "Tip forward"), LOCTEXT("TipForwardTip", "Tip the model a quarter turn, its top toward the front."), EQuarterTurn::Forward)
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			Button(LOCTEXT("TipSideways", "Tip sideways"), LOCTEXT("TipSidewaysTip", "Tip the model a quarter turn to the side."), EQuarterTurn::Sideways)
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakePointsStep()
{
	using namespace MantleWeaponBuilderPanelPrivate;
	Kind->SetShowAiming(false);
	TSharedRef<SMantleBuilderViewport> Viewport = MakeViewport();
	PointViewport = Viewport;

	// The aiming controls show only for a kind that has a Sight point.
	auto SightVisibility = [this]
	{
		for (const FMantleBuilderPointRole& Role : Kind->GetRoles())
			if (Role.Role == FName(TEXT("Sight"))) return EVisibility::Visible;
		return EVisibility::Collapsed;
	};

	TSharedRef<SVerticalBox> RoleList = SNew(SVerticalBox);
	const TArray<FMantleBuilderPointRole> Roles = Kind->GetRoles();
	for (const FMantleBuilderPointRole& Role : Roles)
	{
		const FName RoleName = Role.Role;
		FText Label = FriendlyRoleLabel(Role, Working->Hold);
		if (!Role.bRequired)
		{
			Label = FText::Format(LOCTEXT("OptionalRole", "{0} (optional)"), Label);
		}
		RoleList->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(SButton)
			.ToolTipText(FriendlyRoleHelp(Role, Working->Hold))
			.HAlign(HAlign_Fill)
			.OnClicked_Lambda([Viewport, RoleName]
			{
				Viewport->SetSelectedRole(RoleName);
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SBox).WidthOverride(16.f).HeightOverride(16.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Check"))
						.ColorAndOpacity(GoodColor())
						.Visibility_Lambda([this, RoleName] { return MantleBuilderPoints::Find(Working->Points, RoleName) ? EVisibility::Visible : EVisibility::Hidden; })
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(Label)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(16.f).HeightOverride(16.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Warning"))
						.ToolTipText(LOCTEXT("RoleFlagged", "Something about this point needs a look. See the notes under the picture."))
						.Visibility_Lambda([this, Role]
						{
							return IsRoleFlagged(Role, Kind->Check(Working->Points)) ? EVisibility::Visible : EVisibility::Hidden;
						})
					]
				]
			]
		];
	}
	if (Roles.Num() > 0)
	{
		Viewport->SetSelectedRole(Roles[0].Role);
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
		[
			SNew(SBox).WidthOverride(250.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					RoleList
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 4.f)
				[
					SNew(SButton)
					.Text(LOCTEXT("ResetThisPoint", "Reset this point"))
					.ToolTipText(LOCTEXT("ResetThisPointTip", "Put the selected point back where we guessed it."))
					.OnClicked_Lambda([this, Viewport]
					{
						Viewport->ResetSelectedToGuess();
						Working->Points = Viewport->GetPoints();
						return FReply::Handled();
					})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SButton)
					.Text(LOCTEXT("ResetAllPoints", "Reset all points"))
					.ToolTipText(LOCTEXT("ResetAllPointsTip", "Put every point back where we guessed it."))
					.OnClicked_Lambda([this, Viewport]
					{
						Viewport->ResetAllToGuess();
						Working->Points = Viewport->GetPoints();
						return FReply::Handled();
					})
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 4.f)
				[
					SNew(SCheckBox)
					.Visibility_Lambda(SightVisibility)
					.ToolTipText(LOCTEXT("ShowAimingTip", "Pose the figure aiming, and show where the player's eye will be and the line of sight through your sight point."))
					.IsChecked_Lambda([this] { return Kind->GetShowAiming() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this, Viewport](ECheckBoxState State)
					{
						Kind->SetShowAiming(State == ECheckBoxState::Checked);
						Viewport->RefreshFromKind();
					})
					[
						SNew(STextBlock).Text(LOCTEXT("ShowAiming", "Show aiming"))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Visibility_Lambda(SightVisibility)
					.AutoWrapText(true)
					.Text(LOCTEXT("ShowAimingHelp", "Shows the player's eye and the line of sight through your aim point. Check the line and shoulder clearance."))
				]
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1.f)
			[
				SNew(SBox).MinDesiredHeight(260.f)
				[
					Viewport
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(WarnColor())
				.Text_Lambda([this] { return WarningsText(); })
			]
		];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeStrikeRows()
{
	using namespace MantleWeaponBuilderPanelPrivate;
	return SNew(SVerticalBox)
		.Visibility_Lambda([this] { return MantleWeaponBuilderLogic::HasStrike(*Working) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
		+ SVerticalBox::Slot().AutoHeight()[MakeRow(LOCTEXT("StrikeDamage", "Melee strike damage (0–1000)"),
			LOCTEXT("StrikeDamageTip", "How much a strike with the Melee key hurts. 100 is the usual."),
			MakeFloatSpin(0.f, 1000.f, 1.f, [this] { return Working->StrikeDamage; }, [this](float V) { Working->StrikeDamage = FMath::Clamp(V, 0.f, 1000.f); }))]
		+ SVerticalBox::Slot().AutoHeight()[MakeRow(LOCTEXT("StrikeReach", "Melee strike reach (50–1000 cm)"),
			LOCTEXT("StrikeReachTip", "How far a strike with the Melee key reaches. 350 is the usual."),
			MakeFloatSpin(50.f, 1000.f, 10.f, [this] { return Working->StrikeReach; }, [this](float V) { Working->StrikeReach = FMath::Clamp(V, 50.f, 1000.f); }))]
		+ SVerticalBox::Slot().AutoHeight()[MakeRow(LOCTEXT("StrikeLaunch", "Melee strike knockback (0–5000 cm/s)"),
			LOCTEXT("StrikeLaunchTip", "How hard a strike throws the character it hurts. 2200 is the usual; 0 throws no one."),
			MakeFloatSpin(0.f, 5000.f, 50.f, [this] { return Working->StrikeLaunch; }, [this](float V) { Working->StrikeLaunch = FMath::Clamp(V, 0.f, 5000.f); }))];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeTuningStep()
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderPanelPrivate;
	if (Working->Hold == EMantleWeaponHold::Consumable)
	{
		// A consumable is used up, not fired: its own few settings replace the attack ones.
		const TArray<TPair<EMantleWeaponSourceUseStyle, FText>> Styles = {
			{ EMantleWeaponSourceUseStyle::EatDrink, LOCTEXT("StyleEatDrink", "Eat or drink (bottle to the lips)") },
			{ EMantleWeaponSourceUseStyle::Use, LOCTEXT("StyleUseIt", "Use (lift the hand and crush; medkits)") },
		};
		const TArray<TPair<EMantleWeaponSourceConsumableEffect, FText>> Effects = {
			{ EMantleWeaponSourceConsumableEffect::Heal, LOCTEXT("EffectHeal", "Heal") },
			{ EMantleWeaponSourceConsumableEffect::Stamina, LOCTEXT("EffectStamina", "Stamina") },
			{ EMantleWeaponSourceConsumableEffect::Hunger, LOCTEXT("EffectHunger", "Hunger") },
			{ EMantleWeaponSourceConsumableEffect::Thirst, LOCTEXT("EffectThirst", "Thirst") },
			{ EMantleWeaponSourceConsumableEffect::None, LOCTEXT("EffectNone", "Nothing of its own (a script does it)") },
		};
		const TFunction<EVisibility()> ShowHeal = [this]
		{
			return Working->Consumable.Effect == EMantleWeaponSourceConsumableEffect::Heal ? EVisibility::Visible : EVisibility::Collapsed;
		};
		const TFunction<EVisibility()> ShowAmount = [this]
		{
			const EMantleWeaponSourceConsumableEffect Effect = Working->Consumable.Effect;
			return Effect != EMantleWeaponSourceConsumableEffect::Heal && Effect != EMantleWeaponSourceConsumableEffect::None ? EVisibility::Visible : EVisibility::Collapsed;
		};
		return SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(0.f, 6.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					// The style only picks Mantle's own animation: with the creator's Use clip it has nothing to choose.
					SNew(SBox).IsEnabled_Lambda([this] { return Working->ClipUse.IsNull(); })
					[
						MakeRow(LOCTEXT("UseStyle", "How it is used"),
							LOCTEXT("UseStyleTip", "Eat or drink plays the drinking animation of whatever the character holds. Use plays the lift-and-crush animation, a good fit for a medkit."),
							MakeChoiceControl<EMantleWeaponSourceUseStyle>(Styles, [this] { return Working->Consumable.Style; }, [this](EMantleWeaponSourceUseStyle V) { Working->Consumable.Style = V; }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility_Lambda([this] { return Working->ClipUse.IsNull() ? EVisibility::Collapsed : EVisibility::Visible; })
					.Text(LOCTEXT("UseStyleOwnClip", "Your own Use animation plays instead."))
				]
				+ SVerticalBox::Slot().AutoHeight()[MakeRow(LOCTEXT("UseEffect", "What it does"),
					LOCTEXT("UseEffectTip", "Heal gives health. Stamina, Hunger and Thirst give that instead. Nothing gives none of its own: a script in your place does the rest."),
					MakeChoiceControl<EMantleWeaponSourceConsumableEffect>(Effects, [this] { return Working->Consumable.Effect; }, [this](EMantleWeaponSourceConsumableEffect V) { Working->Consumable.Effect = V; }))]
				+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).Visibility_Lambda([ShowHeal] { return ShowHeal(); })[MakeRow(LOCTEXT("Heal", "Health given"),
					LOCTEXT("HealTip", "How much health one use gives, from 1 to 1000, up to the character's maximum."),
					MakeFloatSpin(1.f, 1000.f, 5.f, [this] { return Working->Consumable.Heal; }, [this](float V) { Working->Consumable.Heal = V; }))]]
				+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).Visibility_Lambda([ShowHeal] { return ShowHeal(); })[MakeRow(LOCTEXT("HealSeconds", "Spread over (seconds)"),
					LOCTEXT("HealSecondsTip", "0 gives all of it at once. Above 0 spreads it evenly over this many seconds."),
					MakeFloatSpin(0.f, 60.f, 0.5f, [this] { return Working->Consumable.HealSeconds; }, [this](float V) { Working->Consumable.HealSeconds = V; }))]]
				+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).Visibility_Lambda([ShowAmount] { return ShowAmount(); })[MakeRow(LOCTEXT("Amount", "Amount"),
					LOCTEXT("AmountTip", "How much one use gives, from 1 to 10000, up to the character's maximum."),
					MakeFloatSpin(1.f, 10000.f, 5.f, [this] { return Working->Consumable.Amount; }, [this](float V) { Working->Consumable.Amount = V; }))]]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility_Lambda([ShowAmount] { return ShowAmount(); })
					.Text_Lambda([this]
					{
						switch (Working->Consumable.Effect)
						{
						case EMantleWeaponSourceConsumableEffect::Hunger: return LOCTEXT("HungerNote", "Hunger counts only in places whose script turns it on.");
						case EMantleWeaponSourceConsumableEffect::Thirst: return LOCTEXT("ThirstNote", "Thirst counts only in places whose script turns it on.");
						default: return LOCTEXT("StaminaNote", "Stamina counts only in places whose script turns it on.");
						}
					})
				]
				+ SVerticalBox::Slot().AutoHeight()[MakeRow(LOCTEXT("Uses", "Uses"),
					LOCTEXT("UsesTip", "How many times it can be used before it is gone."),
					MakeIntSpin(1, 100, [this] { return Working->Consumable.Uses; }, [this](int32 V) { Working->Consumable.Uses = V; }))]
				+ SVerticalBox::Slot().AutoHeight()
				[
					// With the creator's Use clip the game ignores a chosen use time: the use lasts as long as the clip.
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility_Lambda([this] { return FMantleConsumableEffect::OffersUseTime(*Working) ? EVisibility::Collapsed : EVisibility::Visible; })
					.Text(LOCTEXT("UseTimeOwnClip", "Use time: set by your Use animation."))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
				[
					SNew(SCheckBox)
					.Visibility_Lambda([this] { return FMantleConsumableEffect::OffersUseTime(*Working) ? EVisibility::Visible : EVisibility::Collapsed; })
					.IsChecked_Lambda([this] { return Working->Consumable.bOverrideUseSeconds ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { Working->Consumable.bOverrideUseSeconds = State == ECheckBoxState::Checked; })
					.ToolTipText(LOCTEXT("OverrideUseTimeTip", "Off: one use takes as long as the animation (2.5 seconds). On: the animation plays faster or slower to fit the time below."))
					[
						SNew(STextBlock).Text(LOCTEXT("OverrideUseTime", "Choose how long one use takes"))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).Visibility_Lambda([this]
					{
						return Working->Consumable.bOverrideUseSeconds && FMantleConsumableEffect::OffersUseTime(*Working) ? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						MakeRow(LOCTEXT("UseSeconds", "Use time (seconds)"), LOCTEXT("UseSecondsTip", "From 0.5 to 10 seconds. The effect happens at the same point of the animation, scaled to this time."),
							MakeFloatSpin(0.5f, 10.f, 0.1f, [this] { return Working->Consumable.UseSeconds; }, [this](float V) { Working->Consumable.UseSeconds = V; }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()[MakeRow(LOCTEXT("Cooldown", "Wait between uses (seconds)"),
					LOCTEXT("CooldownTip", "How long after a use before it can be used again. 0 means no wait."),
					MakeFloatSpin(0.f, 600.f, 0.5f, [this] { return Working->Consumable.CooldownSeconds; }, [this](float V) { Working->Consumable.CooldownSeconds = V; }))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this] { return Working->Consumable.bMoveWhileUsing ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { Working->Consumable.bMoveWhileUsing = State == ECheckBoxState::Checked; })
					.ToolTipText(LOCTEXT("MoveWhileUsingTip", "On: the character can walk while using it. Off: the character stands still until the use ends. Sprinting, jumping or dodging cancels a use before it takes effect and nothing is spent."))
					[
						SNew(STextBlock).Text(LOCTEXT("MoveWhileUsing", "Can walk while using"))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()[MakeStrikeRows()]
			];
	}
	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	auto AddHeading = [&Rows](const FText& Text)
	{
		Rows->AddSlot().AutoHeight().Padding(0.f, 12.f, 0.f, 3.f)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle")).Text(Text)
		];
	};
	auto AddRowWhen = [&Rows](const FText& Label, const FText& Tip, const TSharedRef<SWidget>& Control, TFunction<EVisibility()> Visibility)
	{
		const TSharedRef<SWidget> Row = MakeRow(Label, Tip, Control);
		Rows->AddSlot().AutoHeight()
		[
			SNew(SBox).Visibility_Lambda([Visibility] { return Visibility(); })[Row]
		];
	};
	auto AddRow = [&AddRowWhen](const FText& Label, const FText& Tip, const TSharedRef<SWidget>& Control)
	{
		AddRowWhen(Label, Tip, Control, [] { return EVisibility::Visible; });
	};
	auto AddToggleWhen = [&Rows](const FText& Label, const FText& Tip, TFunction<bool()> Get, TFunction<void(bool)> Set,
		TFunction<EVisibility()> Visibility, TFunction<bool()> IsEnabled)
	{
		Rows->AddSlot().AutoHeight().Padding(0.f, 3.f)
		[
			SNew(SBox).Visibility_Lambda([Visibility] { return Visibility(); })
			[
				SNew(SCheckBox)
				.IsEnabled_Lambda([IsEnabled] { return IsEnabled(); })
				.IsChecked_Lambda([Get] { return Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Set](ECheckBoxState State) { Set(State == ECheckBoxState::Checked); })
				.ToolTipText(Tip)
				[
					SNew(STextBlock).Text(Label)
				]
			]
		];
	};
	auto AddToggle = [&AddToggleWhen](const FText& Label, const FText& Tip, TFunction<bool()> Get, TFunction<void(bool)> Set)
	{
		AddToggleWhen(Label, Tip, Get, Set, [] { return EVisibility::Visible; }, [] { return true; });
	};
	auto AddFloatWhen = [&AddRowWhen](const FText& Label, const FText& Tip, float Min, float Max, float Delta,
		TFunction<float()> Get, TFunction<void(float)> Set, TFunction<EVisibility()> Visibility)
	{
		AddRowWhen(Label, Tip, MakeFloatSpin(Min, Max, Delta, Get, Set), Visibility);
	};
	auto AddIntWhen = [&AddRowWhen](const FText& Label, const FText& Tip, int32 Min, int32 Max,
		TFunction<int32()> Get, TFunction<void(int32)> Set, TFunction<EVisibility()> Visibility)
	{
		AddRowWhen(Label, Tip, MakeIntSpin(Min, Max, Get, Set), Visibility);
	};

	const FMantleWeaponDocHoldInfo& Info = HoldInfo(Working->Hold);
	TArray<TPair<EMantleWeaponSourceDelivery, FText>> Deliveries;
	const bool bGun = IsFirearm(Working->Hold);
	Deliveries.Emplace(EMantleWeaponSourceDelivery::Default, DeliveryLabel(EMantleWeaponSourceDelivery::Default));
	for (const EMantleWeaponDocDelivery Delivery : Info.Deliveries)
	{
		if (!MantleWeaponBuilderLogic::IsDeliveryOffered(MantleWeaponBuilderLogic::ToDocHold(Working->Hold), Delivery))
		{
			continue;
		}
		const auto SourceDelivery = static_cast<EMantleWeaponSourceDelivery>(static_cast<uint8>(Delivery) + 1);
		Deliveries.Emplace(SourceDelivery, DeliveryLabel(SourceDelivery, bGun));
	}
	TArray<TPair<EMantleWeaponSourceResource, FText>> Resources;
	Resources.Emplace(EMantleWeaponSourceResource::Default, ResourceLabel(EMantleWeaponSourceResource::Default));
	for (const EMantleWeaponDocResource Resource : Info.Resources)
	{
		const auto SourceResource = static_cast<EMantleWeaponSourceResource>(static_cast<uint8>(Resource) + 1);
		Resources.Emplace(SourceResource, ResourceLabel(SourceResource));
	}
	TArray<TPair<FName, FText>> SocketChoices;
	SocketChoices.Emplace(NAME_None, LOCTEXT("UseDefaultSweep", "Use this hold's usual points"));
	for (const FMantleBuilderPointRole& Role : Kind->GetRoles())
	{
		SocketChoices.Emplace(Role.Role, FriendlyRoleLabel(Role, Working->Hold));
	}

	AddHeading(LOCTEXT("DeliveryHeading", "How it works"));
	// Round 4 step 5: how the weapon is held, where the hold has more than one built stance (a spear: ready, or resting on the shoulder; a two-handed
	// sword: greatsword or longsword). Step 6: first among the rows, because the longsword's Draw style and Dodge rows below depend on it.
	const TArray<FString> Stances = MantleWeaponBuilderLogic::OfferedStances(Working->Hold);
	if (Stances.Num() > 1)
	{
		TArray<TPair<FName, FText>> StanceChoices;
		StanceChoices.Emplace(NAME_None, FText::Format(LOCTEXT("StanceDefault", "Hold default ({0})"), StanceLabel(Stances[0])));
		for (const FString& Stance : Stances)
		{
			StanceChoices.Emplace(FName(*Stance), StanceLabel(Stance));
		}
		const FText StanceTip = Working->Hold == EMantleWeaponHold::Melee2h
			? LOCTEXT("StanceTwoHandedTip", "How the two-handed sword fights: the greatsword (the default) is heavy, with a spin and three charge levels. The longsword is lighter and quicker, with a three-hit combo, one charged thrust, a lunging power thrust, three dodges (the Dodge row) and a back or hip draw (the Draw style row).")
			: Working->Hold == EMantleWeaponHold::Staff
			? LOCTEXT("StanceStaffTip", "How the staff is held: the wizard (the default) holds it upright and casts. The Battle Mage holds it low and reversed and fights up close: left mouse and the Melee key swing a four-hit combo, holding the Melee key leaps and slams the staff down, and with the aim held left mouse throws fireballs from the left hand. A Battle Mage never charges or channels a beam (it needs the projectile attack style for its fireballs), and has no Tap, Hold or charge choice.")
			: LOCTEXT("StanceTip", "How the spear is carried: ready, held up at all times (the default), or resting on the shoulder out of a fight. On the shoulder it comes down with the first attack, block or throw and goes back up after five quiet seconds. It shows only while the spear is held with a shield.");
		AddRow(LOCTEXT("Stance", "Stance"), StanceTip,
			MakeChoiceControl<FName>(StanceChoices, [this] { return Working->Stance; }, [this](FName Value)
			{
				Working->Stance = Value;
				// The longsword's dodge and draw go with it: a two-handed sword back in its own stance keeps neither. A Battle Mage keeps no look.
				MantleWeaponBuilderLogic::DropInvalidStyles(*Working);
				MantleWeaponBuilderLogic::DropInvalidLooks(*Working);
			}));
	}
	if (Info.EquipStyles.Num() > 1)
	{
		TArray<TPair<FName, FText>> EquipStyles;
		const FString& DefaultStyle = Info.EquipStyles[0];
		EquipStyles.Emplace(NAME_None, FText::Format(LOCTEXT("EquipStyleDefault", "Hold default ({0})"), EquipStyleLabel(DefaultStyle)));
		for (const FString& Style : Info.EquipStyles)
		{
			EquipStyles.Emplace(FName(*Style), EquipStyleLabel(Style));
		}
		const FText EquipStyleTip = Working->Hold == EMantleWeaponHold::Bow
			? LOCTEXT("EquipStyleBowTip", "The normal draw comes from the back. Equip 01–04 play after that draw; the standard back holster and carry are kept.")
			: Working->Hold == EMantleWeaponHold::Melee2h
				? LOCTEXT("EquipStyleLongswordTip", "How the longsword is drawn: from the back over the shoulder (the default) or from the hip. The greatsword has one draw.")
				: LOCTEXT("EquipStyleMeleeTip", "When paired with a shield, choose the sword's hip draw, back draw or overhead flourish. The hip draw is the default.");
		// Round 4 step 6: a two-handed sword draws one way unless it is the longsword, so the row shows with that stance only.
		AddRowWhen(LOCTEXT("EquipStyle", "Draw style"), EquipStyleTip,
			MakeChoiceControl<FName>(EquipStyles, [this] { return Working->EquipStyle; }, [this](FName Value) { Working->EquipStyle = Value; }),
			[this] { return MantleWeaponBuilderLogic::OfferedEquipStyles(*Working).Num() > 1 ? EVisibility::Visible : EVisibility::Collapsed; });
	}
	// Round 2: the dodge (Left Alt, gamepad B) where the hold has more than one look; a roll is the same for every look.
	if (Info.DodgeStyles.Num() > 1)
	{
		TArray<TPair<FName, FText>> DodgeStyles;
		DodgeStyles.Emplace(NAME_None, FText::Format(LOCTEXT("DodgeStyleDefault", "Hold default ({0})"), DodgeStyleLabel(Info.DodgeStyles[0])));
		for (const FString& Style : Info.DodgeStyles)
		{
			DodgeStyles.Emplace(FName(*Style), DodgeStyleLabel(Style));
		}
		const FText DodgeStyleTip = Working->Hold == EMantleWeaponHold::Unarmed
			? LOCTEXT("DodgeStyleUnarmedTip", "How the holder dodges: a long dash (the default) or a short sidestep.")
			: Working->Hold == EMantleWeaponHold::Melee2h
			? LOCTEXT("DodgeStyleLongswordTip", "How the longsword dodges: an upright step (the default), a crouched sidestep or a long dash. The greatsword has one dodge.")
			: LOCTEXT("DodgeStyleShieldTip", "How the holder dodges with a shield: an upright step (the default), a crouched sidestep or a long dash. A sword uses it while paired with a shield; without one it falls back to the shield's.");
		// Round 4 step 6: a two-handed sword has one dodge unless it is the longsword, so the row shows with that stance only.
		AddRowWhen(LOCTEXT("DodgeStyle", "Dodge"), DodgeStyleTip,
			MakeChoiceControl<FName>(DodgeStyles, [this] { return Working->DodgeStyle; }, [this](FName Value) { Working->DodgeStyle = Value; }),
			[this] { return MantleWeaponBuilderLogic::OfferedDodgeStyles(*Working).Num() > 1 ? EVisibility::Visible : EVisibility::Collapsed; });
	}
	// Round 3: the combo where the hold has more than one chain of attacks.
	if (Info.ComboSets.Num() > 1)
	{
		TArray<TPair<FName, FText>> ComboSets;
		ComboSets.Emplace(NAME_None, FText::Format(LOCTEXT("ComboSetDefault", "Hold default ({0})"), ComboSetLabel(Info.ComboSets[0])));
		for (const FString& Set : Info.ComboSets)
		{
			ComboSets.Emplace(FName(*Set), ComboSetLabel(Set));
		}
		const FText ComboSetTip = Working->Hold == EMantleWeaponHold::Unarmed
			? LOCTEXT("ComboSetUnarmedTip", "The chain of attacks: punches (the default), an overhand chain, a hammer chain or a quick jab and cross. Empty hands always punch.")
			: Working->Hold == EMantleWeaponHold::Spear
				? LOCTEXT("ComboSetSpearTip", "The chain of attacks: quick (the default), long or lunge. It plays when the spear is held without a shield.")
				: LOCTEXT("ComboSetSwordTip", "The chain of attacks: chop and stab (the default), spin or a second chain. It plays while the sword is paired with a shield; a lone sword has one chain.");
		AddRow(LOCTEXT("ComboSet", "Combo"), ComboSetTip,
			MakeChoiceControl<FName>(ComboSets, [this] { return Working->ComboSet; }, [this](FName Value) { Working->ComboSet = Value; }));
	}
	// Round 3: where the bow's hand goes for the next arrow.
	if (Info.Quivers.Num() > 1)
	{
		TArray<TPair<FName, FText>> Quivers;
		Quivers.Emplace(NAME_None, FText::Format(LOCTEXT("QuiverDefault", "Hold default ({0})"), QuiverLabel(Info.Quivers[0])));
		for (const FString& Position : Info.Quivers)
		{
			Quivers.Emplace(FName(*Position), QuiverLabel(Position));
		}
		AddRow(LOCTEXT("Quiver", "Quiver"),
			LOCTEXT("QuiverTip", "Where the archer's hand goes for the next arrow: over the shoulder (the default), at the hip or at the side. The nock animation follows it, standing and crouched."),
			MakeChoiceControl<FName>(Quivers, [this] { return Working->Quiver; }, [this](FName Value) { Working->Quiver = Value; }));
	}
	// Round 3: how the archer holds the bow to shoot.
	if (Info.ShootingStyles.Num() > 1)
	{
		TArray<TPair<FName, FText>> Styles;
		Styles.Emplace(NAME_None, FText::Format(LOCTEXT("ShootingStyleDefault", "Hold default ({0})"), ShootingStyleLabel(Info.ShootingStyles[0])));
		for (const FString& Style : Info.ShootingStyles)
		{
			Styles.Emplace(FName(*Style), ShootingStyleLabel(Style));
		}
		AddRow(LOCTEXT("ShootingStyle", "Shooting style"),
			LOCTEXT("ShootingStyleTip", "How the archer holds the bow to shoot: the classic archer (the default), side-on with the string at the cheek, or held flat at chest height like a crossbow. The aim, draw and release follow it, standing and crouched."),
			MakeChoiceControl<FName>(Styles, [this] { return Working->ShootingStyle; }, [this](FName Value) { Working->ShootingStyle = Value; }));
	}
	// Round 4 step 2: what a tap and what a hold do on a staff that throws spells.
	if (Info.TapLooks.Num() > 1)
	{
		TArray<TPair<FName, FText>> TapLooks;
		TapLooks.Emplace(NAME_None, FText::Format(LOCTEXT("TapLookDefault", "Hold default ({0})"), TapLookLabel(Info.TapLooks[0])));
		for (const FString& Look : Info.TapLooks)
		{
			TapLooks.Emplace(FName(*Look), TapLookLabel(Look));
		}
		AddRowWhen(LOCTEXT("TapLook", "Tap"),
			LOCTEXT("TapLookTip", "What a tap casts: a bolt from the staff's head (taps in a row take turns between three swings), a fireball from the left hand, or the aimed shock cast at once."),
			MakeChoiceControl<FName>(TapLooks, [this] { return Working->TapLook; }, [this](FName Value) { Working->TapLook = Value; }),
			[this] { return MantleWeaponBuilderLogic::StaffCastsSpells(*Working) && !MantleWeaponBuilderLogic::IsBattleMage(*Working) ? EVisibility::Visible : EVisibility::Collapsed; });
		// The hold looks follow the beam and the charge: the beam looks only with a beam, the charge looks only with a charged attack on.
		AddRowWhen(LOCTEXT("HoldLook", "Hold"),
			LOCTEXT("HoldLookTip", "What holding the attack button does, aiming or not: channel the beam (a staff with a beam: thrust forward, from the staff planted in a crouch, or whirled overhead), or charge a stronger spell (needs the charged attack on): a charged blast, a fireball held in the left hand, a sky call or a whirl."),
			MakeLiveChoiceControl<FName>([this]
			{
				TArray<TPair<FName, FText>> HoldLooks;
				const FString Default = MantleWeaponBuilderLogic::StaffHasBeam(*Working) ? TEXT("beam") : TEXT("chargedBlast");
				HoldLooks.Emplace(NAME_None, FText::Format(LOCTEXT("HoldLookDefault", "Hold default ({0})"), HoldLookLabel(Default)));
				for (const FString& Look : MantleWeaponBuilderLogic::OfferedHoldLooks(*Working))
				{
					HoldLooks.Emplace(FName(*Look), HoldLookLabel(Look));
				}
				return HoldLooks;
			}, [this] { return Working->HoldLook; }, [this](FName Value) { Working->HoldLook = Value; }),
			[this] { return MantleWeaponBuilderLogic::StaffCastsSpells(*Working) && !MantleWeaponBuilderLogic::IsBattleMage(*Working) ? EVisibility::Visible : EVisibility::Collapsed; });
	}
	if (Deliveries.Num() > 2)
	{
		// #905: SetDelivery starts a gun's beam or launched round from usable numbers, and keeps the effect style one the attack can use.
		AddRow(LOCTEXT("Delivery", "Attack style"), bGun
				? LOCTEXT("DeliveryTipGun", "An instant shot hits at once. A flying round travels and can burst where it lands, like a grenade or rocket launcher. A beam keeps hurting while the trigger is held, like a laser or a flamethrower.")
				: LOCTEXT("DeliveryTip", "Choose one of the actions this hold supports."),
			MakeChoiceControl<EMantleWeaponSourceDelivery>(Deliveries, [this] { return Working->Delivery; }, [this](EMantleWeaponSourceDelivery V)
			{
				MantleWeaponBuilderLogic::SetDelivery(*Working, V);
				MantleWeaponBuilderLogic::DropInvalidLooks(*Working);
			}));
	}
	// #909: a staff's held beam can also throw spells (a tap casts, holding is the beam).
	AddToggleWhen(LOCTEXT("SpellsBesideBeam", "Also throws spells"), LOCTEXT("SpellsBesideBeamTip", "A tap throws a spell and holding the button channels the beam. While aiming, a tap throws an aimed spell and holding charges one (with a charged attack on)."),
		[this] { return Working->bSpellsBesideBeam; },
		[this](bool V)
		{
			Working->bSpellsBesideBeam = V;
			MantleWeaponBuilderLogic::DropInvalidLooks(*Working);
		},
		[this] { return Working->Hold == EMantleWeaponHold::Staff && EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Beam ? EVisibility::Visible : EVisibility::Collapsed; },
		[] { return true; });
	if (Resources.Num() > 2)
	{
		AddRow(LOCTEXT("Resource", "What it uses"), LOCTEXT("ResourceTip", "Choose only a resource supported by this hold."),
			MakeChoiceControl<EMantleWeaponSourceResource>(Resources, [this] { return Working->Resource; }, [this](EMantleWeaponSourceResource V) { Working->Resource = V; }));
	}

	const TArray<TPair<EMantleWeaponSourceStyle, FText>> ElementStyles = StyleChoices(true);
	const TArray<TPair<EMantleWeaponSourceStyle, FText>> FirearmStyles = StyleChoices(false);
	const TFunction<bool()> StyleIsElement = [this] { return MantleWeaponBuilderLogic::PicksElement(Working->Hold, EffectiveDelivery(*Working)); };
	const TFunction<EVisibility()> bHasStyle = [this]
	{
		return EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Sweep
			&& !Working->bOverrideStyle && !Working->bOverrideColor
			? EVisibility::Collapsed : EVisibility::Visible;
	};
	AddToggleWhen(LOCTEXT("OverrideStyle", "Choose an effect style"), LOCTEXT("OverrideStyleTip", "Use a built-in style such as fire, ice, laser or arcane instead of this hold's usual effect."),
		[this] { return Working->bOverrideStyle; }, [this](bool V) { Working->bOverrideStyle = V; }, bHasStyle, [] { return true; });
	// #905: one row of elements (a staff, a bow, a gun's flying round or beam) and one of firearm styles (a gun's instant shot); the
	// attack style shows the one it can use.
	AddRowWhen(LOCTEXT("Style", "Effect style"), LOCTEXT("StyleTip", "The built-in effect and sound style used by this attack."),
		MakeChoiceControl<EMantleWeaponSourceStyle>(ElementStyles, [this] { return Working->Style; }, [this](EMantleWeaponSourceStyle V) { Working->Style = V; }),
		[this, bHasStyle, StyleIsElement] { return bHasStyle() == EVisibility::Visible && EffectiveDelivery(*Working) != EMantleWeaponDocDelivery::Sweep && Working->bOverrideStyle && StyleIsElement() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddRowWhen(LOCTEXT("Style", "Effect style"), LOCTEXT("StyleTipGun", "The built-in shot effect and sound style. For an element such as laser or fire, pick a flying round or a beam above."),
		MakeChoiceControl<EMantleWeaponSourceStyle>(FirearmStyles, [this] { return Working->Style; }, [this](EMantleWeaponSourceStyle V) { Working->Style = V; }),
		[this, bHasStyle, StyleIsElement] { return bHasStyle() == EVisibility::Visible && EffectiveDelivery(*Working) != EMantleWeaponDocDelivery::Sweep && Working->bOverrideStyle && !StyleIsElement() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddToggleWhen(LOCTEXT("OverrideColor", "Choose a custom effect color"), LOCTEXT("OverrideColorTip", "Tint the built-in effect with your own color."),
		[this] { return Working->bOverrideColor; }, [this](bool V) { Working->bOverrideColor = V; }, bHasStyle, [] { return true; });
	TSharedRef<SHorizontalBox> Color = SNew(SHorizontalBox);
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		const TCHAR* ChannelName = Channel == 0 ? TEXT("R") : Channel == 1 ? TEXT("G") : TEXT("B");
		Color->AddSlot().FillWidth(1.f).Padding(Channel == 0 ? 0.f : 4.f, 0.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(ChannelName))]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SSpinBox<int32>).MinValue(0).MaxValue(255).Value_Lambda([this, Channel]
				{
					const FColor C = Working->Color;
					return Channel == 0 ? C.R : Channel == 1 ? C.G : C.B;
				})
				.OnValueChanged_Lambda([this, Channel](int32 V)
				{
					if (Channel == 0) Working->Color.R = static_cast<uint8>(V);
					else if (Channel == 1) Working->Color.G = static_cast<uint8>(V);
					else Working->Color.B = static_cast<uint8>(V);
				})
				.OnValueCommitted_Lambda([this, Channel](int32 V, ETextCommit::Type)
				{
					if (Channel == 0) Working->Color.R = static_cast<uint8>(V);
					else if (Channel == 1) Working->Color.G = static_cast<uint8>(V);
					else Working->Color.B = static_cast<uint8>(V);
				})
			]
		];
	}
	AddRowWhen(LOCTEXT("Color", "Effect color (RGB)"), LOCTEXT("ColorTip", "Red, green and blue values from 0 to 255."), Color,
		[this, bHasStyle] { return bHasStyle() == EVisibility::Visible && EffectiveDelivery(*Working) != EMantleWeaponDocDelivery::Sweep && Working->bOverrideColor ? EVisibility::Visible : EVisibility::Collapsed; });

	AddHeading(LOCTEXT("DamageHeading", "Damage and timing"));
	AddRow(LOCTEXT("Damage", "Damage"), LOCTEXT("DamageTip", "How much health one attack removes."),
		MakeFloatSpin(DamageRange().Min, DamageRange().Max, 1.f,
			[this] { return Working->Tuning.Damage; },
			[this](float V) { Working->Tuning.Damage = V; Working->Tuning = ClampTuning(Working->Tuning); }));
	AddRow(LOCTEXT("AttackRate", "Attacks per second"), LOCTEXT("AttackRateTip", "How often the weapon can attack, cast or throw."),
		MakeFloatSpin(ShotsPerSecondRange().Min, ShotsPerSecondRange().Max, 0.1f,
			[this] { return Working->Tuning.ShotsPerSecond; },
			[this](float V) { Working->Tuning.ShotsPerSecond = V; Working->Tuning = ClampTuning(Working->Tuning); }));
	const TFunction<bool()> UsesRounds = [this]
	{
		const auto Resource = EffectiveResource(*Working);
		return Resource == EMantleWeaponDocResource::Magazine || Resource == EMantleWeaponDocResource::Quiver;
	};
	AddRowWhen(LOCTEXT("MagazineSize", "Rounds or arrows carried"), LOCTEXT("MagazineSizeTip", "How many rounds or arrows are ready before loading again."),
		MakeIntSpin(static_cast<int32>(MagazineSizeRange().Min), static_cast<int32>(MagazineSizeRange().Max),
			[this] { return Working->Tuning.MagazineSize; },
			[this](int32 V) { Working->Tuning.MagazineSize = V; Working->Tuning = ClampTuning(Working->Tuning); }),
		[this, UsesRounds] { return UsesRounds() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddRowWhen(LOCTEXT("SpareAmmo", "Extra rounds or arrows"), LOCTEXT("SpareAmmoTip", "How many more rounds or arrows the player carries."),
		MakeIntSpin(static_cast<int32>(SpareAmmoRange().Min), static_cast<int32>(SpareAmmoRange().Max),
			[this] { return Working->Tuning.SpareAmmo; },
			[this](int32 V) { Working->Tuning.SpareAmmo = V; Working->Tuning = ClampTuning(Working->Tuning); }),
		[this, UsesRounds] { return UsesRounds() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddRowWhen(LOCTEXT("ReloadTime", "Reload or nock time (seconds)"), LOCTEXT("ReloadTimeTip", "How long loading takes when the hold's animation does not set its own timing."),
		MakeFloatSpin(ReloadSecondsRange().Min, ReloadSecondsRange().Max, 0.1f,
			[this] { return Working->Tuning.ReloadSeconds; },
			[this](float V) { Working->Tuning.ReloadSeconds = V; Working->Tuning = ClampTuning(Working->Tuning); }),
		[this, UsesRounds] { return HoldInfo(Working->Hold).bHasReloadStyle && UsesRounds() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddToggleWhen(LOCTEXT("Automatic", "Keep firing while the trigger is held"), LOCTEXT("AutomaticTip", "Turn this off for one shot per click."),
		[this] { return Working->Tuning.bAutomatic; }, [this](bool V) { Working->Tuning.bAutomatic = V; },
		[this, UsesRounds] { return IsFirearm(Working->Hold) && UsesRounds() ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddRowWhen(LOCTEXT("MaxRange", "Maximum range (0 = usual; otherwise 100–100000 cm)"), LOCTEXT("MaxRangeTip", "Set how far a shot, projectile or beam can reach. Choose zero for the usual range, or a value from 100 to 100000 cm."),
		MakeFloatSpin(0.f, 100000.f, 100.f,
			[this] { return Working->Tuning.MaxRange; },
			[this](float V)
			{
				Working->Tuning.MaxRange = V == 0.f ? 0.f : FMath::Clamp(V, 100.f, 100000.f);
				Working->Tuning = ClampTuning(Working->Tuning);
			}),
		[this] { return EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Sweep ? EVisibility::Collapsed : EVisibility::Visible; });

	const TFunction<bool()> IsHitscan = [this] { return EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Hitscan; };
	AddRowWhen(LOCTEXT("TraceRadius", "Shot width"), LOCTEXT("TraceRadiusTip", "The radius in centimeters of the instant shot's hit check."),
		MakeFloatSpin(0.f, 50.f, 0.5f,
			[this] { return Working->Tuning.TraceSweepRadius; },
			[this](float V) { Working->Tuning.TraceSweepRadius = V; Working->Tuning = ClampTuning(Working->Tuning); }),
		[this, IsHitscan] { return IsHitscan() ? EVisibility::Visible : EVisibility::Collapsed; });
	const TFunction<bool()> HasPellets = [this]
	{
		return IsFirearm(Working->Hold) && (Working->Hold == EMantleWeaponHold::PumpShotgun || Working->Tuning.Pellets > 1)
			&& EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Hitscan;
	};
	AddIntWhen(LOCTEXT("Pellets", "Shots in one attack"), LOCTEXT("PelletsTip", "How many separate hit checks one attack makes."), 1, 32,
		[this] { return Working->Tuning.Pellets; },
		[this](int32 V) { Working->Tuning.Pellets = V; Working->Tuning = ClampTuning(Working->Tuning); },
		[this, HasPellets] { return HasPellets() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("Spread", "Shot spread"), LOCTEXT("SpreadTip", "How widely the shots fan out, in degrees."), 0.f, 10.f, 0.1f,
		[this] { return Working->Tuning.PelletSpread; },
		[this](float V) { Working->Tuning.PelletSpread = V; Working->Tuning = ClampTuning(Working->Tuning); },
		[this, HasPellets] { return HasPellets() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("PlainRecoil", "Recoil (−1 = usual)"), LOCTEXT("PlainRecoilTip", "Use −1 for this hold's normal recoil, or set a value from 0 to 30."), -1.f, 30.f, 0.1f,
		[this] { return Working->Tuning.PlainRecoil; },
		[this](float V) { Working->Tuning.PlainRecoil = V < 0.f ? -1.f : V; Working->Tuning = ClampTuning(Working->Tuning); },
		[this] { return IsFirearm(Working->Hold) ? EVisibility::Visible : EVisibility::Collapsed; });
	AddToggleWhen(LOCTEXT("BurstMode", "Fire a short burst per click"), LOCTEXT("BurstModeTip", "Use the hold's burst mode instead of its usual firing mode."),
		[this] { return Working->Tuning.bBurstMode; }, [this](bool V) { Working->Tuning.bBurstMode = V; },
		[this] { return IsFirearm(Working->Hold) ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddIntWhen(LOCTEXT("BurstShots", "Shots in a burst (2–10)"), LOCTEXT("BurstShotsTip", "How many shots one click fires in burst mode. 3 is the usual."), 2, 10,
		[this] { return Working->Tuning.BurstShots; },
		[this](int32 V) { Working->Tuning.BurstShots = V; Working->Tuning = ClampTuning(Working->Tuning); },
		[this] { return IsFirearm(Working->Hold) && Working->Tuning.bBurstMode ? EVisibility::Visible : EVisibility::Collapsed; });
	AddToggleWhen(LOCTEXT("OverrideWeakSpots", "Choose what counts as a headshot"),
		LOCTEXT("OverrideWeakSpotsTip", "Off, a gun's instant shots do extra damage on the head and neck, and arrows, launched rounds and spells do not. On, hits on the parts you tick below do."),
		[this] { return Working->bOverrideWeakSpots; }, [this](bool V) { Working->bOverrideWeakSpots = V; },
		[this] { return MantleWeaponBuilderLogic::CanHeadshot(*Working) ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	const FText WeakSpotLabels[] = { LOCTEXT("WeakSpotHead", "Head"), LOCTEXT("WeakSpotNeck", "Neck"), LOCTEXT("WeakSpotChest", "Chest and shoulders"),
		LOCTEXT("WeakSpotBelly", "Belly and hips"), LOCTEXT("WeakSpotArms", "Arms"), LOCTEXT("WeakSpotHands", "Hands"), LOCTEXT("WeakSpotLegs", "Legs"), LOCTEXT("WeakSpotFeet", "Feet") };
	for (int32 Group = 0; Group < MantleWeaponBuilderLogic::WeakSpotGroups().Num() && Group < static_cast<int32>(UE_ARRAY_COUNT(WeakSpotLabels)); ++Group)
	{
		AddToggleWhen(FText::Format(LOCTEXT("WeakSpotPart", "Headshot: {0}"), WeakSpotLabels[Group]),
			LOCTEXT("WeakSpotPartTip", "A hit here does the weapon's headshot damage. With nothing ticked, no hit does."),
			[this, Group] { return MantleWeaponBuilderLogic::HasWeakSpotGroup(*Working, Group); },
			[this, Group](bool V) { MantleWeaponBuilderLogic::SetWeakSpotGroup(*Working, Group, V); },
			[this] { return Working->bOverrideWeakSpots && MantleWeaponBuilderLogic::CanHeadshot(*Working) ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	}
	const TFunction<EVisibility()> HasCharge = [this]
	{
		// Round 4 step 8: a Battle Mage never charges (the reader refuses its charge).
		return HoldInfo(Working->Hold).Charge != EMantleWeaponDocChargeRule::None && !MantleWeaponBuilderLogic::IsBattleMage(*Working)
			? EVisibility::Visible : EVisibility::Collapsed;
	};
	const TFunction<EVisibility()> ActiveCharge = [this, HasCharge]
	{
		return HasCharge() == EVisibility::Visible
			&& (Working->Charge.bEnabled || HoldInfo(Working->Hold).Charge == EMantleWeaponDocChargeRule::Required)
			? EVisibility::Visible : EVisibility::Collapsed;
	};
	AddHeading(LOCTEXT("ChargeHeading", "Charge and guard"));
	AddToggleWhen(LOCTEXT("EnableCharge", "Allow a charged attack"), LOCTEXT("EnableChargeTip", "Let players hold the attack button to build a stronger attack."),
		[this] { return Working->Charge.bEnabled || HoldInfo(Working->Hold).Charge == EMantleWeaponDocChargeRule::Required; },
		[this](bool V)
		{
			Working->Charge.bEnabled = V;
			MantleWeaponBuilderLogic::DropInvalidLooks(*Working);
		}, HasCharge,
		[this] { return HoldInfo(Working->Hold).Charge != EMantleWeaponDocChargeRule::Required; });
	AddFloatWhen(LOCTEXT("ChargeSeconds", "Time to charge (seconds)"), LOCTEXT("ChargeSecondsTip", "How long a full charge takes."), 0.1f, 10.f, 0.1f,
		[this] { return Working->Charge.Seconds; }, [this](float V) { Working->Charge.Seconds = FMath::Clamp(V, 0.1f, 10.f); }, ActiveCharge);
	AddToggleWhen(LOCTEXT("ChargeRequired", "Require a full charge before attacking"), LOCTEXT("ChargeRequiredTip", "When on, a tap does not attack. Bows always need a draw before release."),
		[this] { return Working->Charge.bRequired || HoldInfo(Working->Hold).Charge == EMantleWeaponDocChargeRule::Required; },
		[this](bool V)
		{
			Working->Charge.bRequired = V;
			if (V) Working->Charge.bEnabled = true;
		}, ActiveCharge,
		[this] { return HoldInfo(Working->Hold).Charge != EMantleWeaponDocChargeRule::Required; });
	AddToggleWhen(LOCTEXT("ReleaseOnFull", "Release automatically when full"), LOCTEXT("ReleaseOnFullTip", "Fire the charged attack as soon as the charge is full."),
		[this] { return Working->Charge.bReleaseOnFull; }, [this](bool V) { Working->Charge.bReleaseOnFull = V; }, ActiveCharge, [] { return true; });
	AddToggleWhen(LOCTEXT("CancelableCharge", "Let players cancel a charge"), LOCTEXT("CancelableChargeTip", "Allow the player to let go without making an attack."),
		[this] { return Working->Charge.bCancelable; }, [this](bool V) { Working->Charge.bCancelable = V; }, ActiveCharge, [] { return true; });

	const TFunction<bool()> CanBlock = [this]
	{
		return HoldInfo(Working->Hold).BlockRule != EMantleWeaponDocBlockRule::None;
	};
	AddToggleWhen(LOCTEXT("Block", "Can block"), LOCTEXT("BlockTip", "This hold can use its block action. On a bow or a staff, right mouse blocks instead of zooming or aiming."),
		[this] { return Working->bBlock; }, [this](bool V) { Working->bBlock = V; },
		[this, CanBlock] { return CanBlock() ? EVisibility::Visible : EVisibility::Collapsed; },
		[this] { return HoldInfo(Working->Hold).BlockRule != EMantleWeaponDocBlockRule::Required; });
	AddToggleWhen(LOCTEXT("BreakOnHeavy", "A heavy attack can break the guard"), LOCTEXT("BreakOnHeavyTip", "A heavy attack can interrupt a block."),
		[this] { return Working->bBreakOnHeavy; }, [this](bool V) { Working->bBreakOnHeavy = V; },
		[this, CanBlock] { return CanBlock() && Working->bBlock ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddFloatWhen(LOCTEXT("StunSeconds", "Stun after a broken guard (0–5 seconds)"),
		LOCTEXT("StunSecondsTip", "How long a player whose guard is broken is stunned: they cannot move, attack or block, and hits still hurt. 0 gives the short guard break with no stun."),
		0.f, 5.f, 0.1f, [this] { return Working->StunSeconds; }, [this](float V) { Working->StunSeconds = FMath::Clamp(V, 0.f, 5.f); },
		[this, CanBlock] { return CanBlock() && Working->bBlock && Working->bBreakOnHeavy ? EVisibility::Visible : EVisibility::Collapsed; });
	AddToggleWhen(LOCTEXT("Parry", "Can parry"),
		LOCTEXT("ParryTip", "Raising the guard just before a melee hit lands parries it. Off, the guard only blocks."),
		[this] { return Working->bParry; }, [this](bool V) { Working->bParry = V; },
		[this, CanBlock] { return CanBlock() && Working->bBlock ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddFloatWhen(LOCTEXT("ParrySeconds", "Parry time (0–5 seconds)"),
		LOCTEXT("ParrySecondsTip", "How long after the guard is raised it still parries. 0.3 is the usual."),
		0.f, 5.f, 0.05f, [this] { return Working->ParrySeconds; }, [this](float V) { Working->ParrySeconds = FMath::Clamp(V, 0.f, 5.f); },
		[this, CanBlock] { return CanBlock() && Working->bBlock && Working->bParry ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("ParryDownSeconds", "Guard down before a parry (0–10 seconds)"),
		LOCTEXT("ParryDownSecondsTip", "How long the guard must have been down before raising it can parry again. 0.5 is the usual."),
		0.f, 10.f, 0.05f, [this] { return Working->ParryDownSeconds; }, [this](float V) { Working->ParryDownSeconds = FMath::Clamp(V, 0.f, 10.f); },
		[this, CanBlock] { return CanBlock() && Working->bBlock && Working->bParry ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("CounterSeconds", "Counter time after a parry (0–10 seconds)"),
		LOCTEXT("CounterSecondsTip", "How long after a parry the next attack is the stronger guard counter. 1 is the usual; 0 gives no counter."),
		0.f, 10.f, 0.1f, [this] { return Working->CounterSeconds; }, [this](float V) { Working->CounterSeconds = FMath::Clamp(V, 0.f, 10.f); },
		[this, CanBlock] { return CanBlock() && Working->bBlock && Working->bParry && Working->Hold == EMantleWeaponHold::Shield ? EVisibility::Visible : EVisibility::Collapsed; });
	AddToggleWhen(LOCTEXT("Plunge", "Plunging attack"),
		LOCTEXT("PlungeTip", "Attacking while falling from high enough dives down and hits everyone near the landing."),
		[this] { return Working->bPlunge; }, [this](bool V) { Working->bPlunge = V; },
		[this] { return HoldInfo(Working->Hold).bHasPlunge ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddFloatWhen(LOCTEXT("PlungeMinHeight", "Plunge from at least (0–5000 cm)"),
		LOCTEXT("PlungeMinHeightTip", "How high over the ground the player must be to plunge. 200 is the usual."),
		0.f, 5000.f, 10.f, [this] { return Working->PlungeMinHeight; }, [this](float V) { Working->PlungeMinHeight = FMath::Clamp(V, 0.f, 5000.f); },
		[this] { return HoldInfo(Working->Hold).bHasPlunge && Working->bPlunge ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("PlungeRadius", "Plunge hits within (50–2000 cm)"),
		LOCTEXT("PlungeRadiusTip", "How far from the landing the plunge hits. 200 is the usual."),
		50.f, 2000.f, 10.f, [this] { return Working->PlungeRadius; }, [this](float V) { Working->PlungeRadius = FMath::Clamp(V, 50.f, 2000.f); },
		[this] { return HoldInfo(Working->Hold).bHasPlunge && Working->bPlunge ? EVisibility::Visible : EVisibility::Collapsed; });
	// Round 3: a bow swings itself on the Melee key (a three-hit bash), on by default.
	const TFunction<bool()> CanBash = [this] { return HoldInfo(Working->Hold).bHasBash; };
	AddToggleWhen(LOCTEXT("Bash", "Bash with the Melee key"),
		LOCTEXT("BashTip", "The bow swings in a three-hit bash on the Melee key, and a running one when the player runs. Off, the Melee key does nothing with this bow."),
		[this] { return Working->bBash; }, [this](bool V) { Working->bBash = V; },
		[CanBash] { return CanBash() ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddFloatWhen(LOCTEXT("BashDamage", "Bash damage (0–1000 per hit)"),
		LOCTEXT("BashDamageTip", "How much each hit of the bash hurts. 20 is the bare-hands punch."),
		0.f, 1000.f, 1.f, [this] { return Working->BashDamage; }, [this](float V) { Working->BashDamage = FMath::Clamp(V, 0.f, 1000.f); },
		[this, CanBash] { return CanBash() && Working->bBash ? EVisibility::Visible : EVisibility::Collapsed; });
	// Round 3 step 12: a shield may be thrown with guard + Melee and comes back to the hand, off by default.
	const TFunction<bool()> CanThrowShield = [this] { return HoldInfo(Working->Hold).bHasShieldThrow; };
	AddToggleWhen(LOCTEXT("ShieldThrow", "Throw with guard + Melee"),
		LOCTEXT("ShieldThrowTip", "With the guard up, a tap of the Melee key throws the shield and holding it aims the throw; the shield flies out and comes back to the hand. Off, guard + Melee bashes."),
		[this] { return Working->bShieldThrow; }, [this](bool V) { Working->bShieldThrow = V; },
		[CanThrowShield] { return CanThrowShield() ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddFloatWhen(LOCTEXT("ShieldThrowRange", "Throw range (100–3000 cm)"),
		LOCTEXT("ShieldThrowRangeTip", "How far the shield flies before it turns back (it stops sooner at a wall or what you aim at). 1000 is 10 m."),
		100.f, 3000.f, 10.f, [this] { return Working->ShieldThrowRange; }, [this](float V) { Working->ShieldThrowRange = FMath::Clamp(V, 100.f, 3000.f); },
		[this, CanThrowShield] { return CanThrowShield() && Working->bShieldThrow ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("ShieldThrowDamage", "Throw damage (0–1000)"),
		LOCTEXT("ShieldThrowDamageTip", "How much the thrown shield hurts each player it hits (once per throw)."),
		0.f, 1000.f, 1.f, [this] { return Working->ShieldThrowDamage; }, [this](float V) { Working->ShieldThrowDamage = FMath::Clamp(V, 0.f, 1000.f); },
		[this, CanThrowShield] { return CanThrowShield() && Working->bShieldThrow ? EVisibility::Visible : EVisibility::Collapsed; });
	// Round 4 step 7: a staff may fight with the Melee key (a three-hit combo, and a hold for a leap), off by default. Step 8: a Battle Mage always
	// does (its own combo), so the row is hidden for it.
	const TFunction<bool()> CanStaffMelee = [this] { return HoldInfo(Working->Hold).bHasStaffMelee && !MantleWeaponBuilderLogic::IsBattleMage(*Working); };
	AddToggleWhen(LOCTEXT("StaffMelee", "Fight with the Melee key"),
		LOCTEXT("StaffMeleeTip", "Tapping the Melee key swings the staff in a three-hit combo; holding it leaps forward and slams the staff down. Each hit does the weapon's damage (the leap twice it), and can be blocked and parried like a sword's. Off, the Melee key does a plain weapon strike."),
		[this] { return Working->bStaffMelee; }, [this](bool V) { Working->bStaffMelee = V; },
		[CanStaffMelee] { return CanStaffMelee() ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddToggleWhen(LOCTEXT("PowerMove", "Power move"),
		LOCTEXT("PowerMoveTip", "Holding the Melee key makes the strong attack of this hold."),
		[this] { return Working->bPowerMove; }, [this](bool V) { Working->bPowerMove = V; },
		[this] { return MantleWeaponBuilderLogic::HasPowerMove(*Working) ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddFloatWhen(LOCTEXT("PowerCooldown", "Wait between power moves (0–60 seconds)"),
		LOCTEXT("PowerCooldownTip", "How long after one power move the next can start. 3 is the usual."),
		0.f, 60.f, 0.1f, [this] { return Working->PowerCooldownSeconds; }, [this](float V) { Working->PowerCooldownSeconds = FMath::Clamp(V, 0.f, 60.f); },
		[this] { return MantleWeaponBuilderLogic::HasPowerMove(*Working) && Working->bPowerMove ? EVisibility::Visible : EVisibility::Collapsed; });
	// The plain strike on the Melee key, of a weapon with no melee of its own.
	Rows->AddSlot().AutoHeight()[MakeStrikeRows()];
	// Round 5 step 0: a staff's one extra on Q (gamepad D-pad up), none by default. All five are offered: telekinesis, blink, heal, the dash and
	// levitate.
	if (HoldInfo(Working->Hold).bHasExtra)
	{
		static const FName Telekinesis(FMantleWeaponDocument::ExtraName(EMantleWeaponDocExtra::Telekinesis));
		static const FName Levitate(FMantleWeaponDocument::ExtraName(EMantleWeaponDocExtra::Levitate));
		static const FName Blink(FMantleWeaponDocument::ExtraName(EMantleWeaponDocExtra::Blink));
		static const FName Heal(FMantleWeaponDocument::ExtraName(EMantleWeaponDocExtra::Heal));
		static const FName Dash(FMantleWeaponDocument::ExtraName(EMantleWeaponDocExtra::Dash));
		TArray<TPair<FName, FText>> Extras;
		Extras.Emplace(NAME_None, LOCTEXT("ExtraNone", "None"));
		Extras.Emplace(Telekinesis, LOCTEXT("ExtraTelekinesis", "Telekinesis"));
		Extras.Emplace(Blink, LOCTEXT("ExtraBlink", "Blink"));
		Extras.Emplace(Heal, LOCTEXT("ExtraHeal", "Heal"));
		Extras.Emplace(Dash, LOCTEXT("ExtraDash", "Dash"));
		Extras.Emplace(Levitate, LOCTEXT("ExtraLevitate", "Levitate"));
		AddRowWhen(LOCTEXT("Extra", "Extra on Q"),
			LOCTEXT("ExtraTip", "What Q (gamepad D-pad up) does with this staff. Telekinesis: tap Q on a physics prop within the lift reach to lift it; left mouse throws it where you aim, Q again slams it down, and it drops by itself when its hold time is up. Anchored props can't be lifted. Blink: vanish and reappear on the ground where you aim, up to its reach. Heal: bow over the staff and heal yourself about a second later, standing still until it lands; a dodge before then cancels it. Levitate: tap Q to float; jump rises, crouch sinks, the movement keys steer; Q again or the time limit drifts you down. Dash: Q dashes straight ahead the way the camera faces, on the ground or once per jump in the air; a wall stops it. None of them uses the staff's charges."),
			// Round 5 steps 3, 4 and 6: picking an extra puts the cooldown at that extra's own (telekinesis 3 s, blink 5, heal 20, the dash 4, levitate 8); the
			// creator can change it after.
			MakeChoiceControl<FName>(Extras, [this] { return Working->Extra; }, [this](FName Value)
			{
				if (Value != Working->Extra)
				{
					const EMantleWeaponDocExtra ExtraKind = Value == Blink ? EMantleWeaponDocExtra::Blink : Value == Heal ? EMantleWeaponDocExtra::Heal
						: Value == Levitate ? EMantleWeaponDocExtra::Levitate : Value == Dash ? EMantleWeaponDocExtra::Dash : EMantleWeaponDocExtra::Telekinesis;
					Working->ExtraCooldownSeconds = static_cast<float>(FMantleWeaponDocument::DefaultExtraCooldownSeconds(ExtraKind));
				}
				Working->Extra = Value;
			}),
			[] { return EVisibility::Visible; });
		AddFloatWhen(LOCTEXT("ExtraCooldown", "Extra cooldown (0–60 s)"),
			LOCTEXT("ExtraCooldownTip", "How long after the extra ends (for telekinesis, after the prop is let go; for levitate, after the landing; for the dash, once you can move again) before Q works again."),
			0.f, 60.f, 0.1f, [this] { return Working->ExtraCooldownSeconds; }, [this](float V) { Working->ExtraCooldownSeconds = FMath::Clamp(V, 0.f, 60.f); },
			[this] { return Working->Extra.IsNone() ? EVisibility::Collapsed : EVisibility::Visible; });
		AddFloatWhen(LOCTEXT("ExtraMaxMass", "Heaviest prop it lifts (1–5000 kg)"),
			LOCTEXT("ExtraMaxMassTip", "Telekinesis leaves anything heavier where it is."),
			1.f, 5000.f, 1.f, [this] { return Working->ExtraMaxMass; }, [this](float V) { Working->ExtraMaxMass = FMath::Clamp(V, 1.f, 5000.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		// Round 5 step 2: telekinesis on players, on by default.
		AddToggleWhen(LOCTEXT("ExtraLiftPlayers", "Lift players too"),
			LOCTEXT("ExtraLiftPlayersTip", "Telekinesis can lift other players (only ones you could hurt) for a few seconds: left mouse throws them the way your movement keys point, a tap of Q slams them down, holding Q chokes them (it never kills). Off, it lifts only props."),
			[this] { return Working->bExtraLiftPlayers; }, [this](bool V) { Working->bExtraLiftPlayers = V; },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
		AddFloatWhen(LOCTEXT("TelekinesisLiftRange", "Lift reach (100–10000 cm)"),
			LOCTEXT("TelekinesisLiftRangeTip", "How far away a prop or a player can be lifted from. 2000 is the usual."),
			100.f, 10000.f, 10.f, [this] { return Working->Telekinesis.LiftRange; }, [this](float V) { Working->Telekinesis.LiftRange = FMath::Clamp(V, 100.f, 10000.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisHoldSeconds", "Holds a prop for (1–60 seconds)"),
			LOCTEXT("TelekinesisHoldSecondsTip", "How long a lifted prop is held before it drops by itself. 5 is the usual."),
			1.f, 60.f, 0.1f, [this] { return Working->Telekinesis.HoldSeconds; }, [this](float V) { Working->Telekinesis.HoldSeconds = FMath::Clamp(V, 1.f, 60.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisThrowSpeed", "Prop throw speed (100–10000 cm/s)"),
			LOCTEXT("TelekinesisThrowSpeedTip", "How fast a thrown prop flies. 2500 is the usual."),
			100.f, 10000.f, 50.f, [this] { return Working->Telekinesis.ThrowSpeed; }, [this](float V) { Working->Telekinesis.ThrowSpeed = FMath::Clamp(V, 100.f, 10000.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisSlamSpeed", "Prop slam speed (100–10000 cm/s)"),
			LOCTEXT("TelekinesisSlamSpeedTip", "How fast a slammed prop goes down. 3000 is the usual."),
			100.f, 10000.f, 50.f, [this] { return Working->Telekinesis.SlamSpeed; }, [this](float V) { Working->Telekinesis.SlamSpeed = FMath::Clamp(V, 100.f, 10000.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisThrowDamage", "Thrown prop damage (0–1000)"),
			LOCTEXT("TelekinesisThrowDamageTip", "How much a thrown prop hurts the first player or NPC it hits. 25 is the usual."),
			0.f, 1000.f, 1.f, [this] { return Working->Telekinesis.ThrowDamage; }, [this](float V) { Working->Telekinesis.ThrowDamage = FMath::Clamp(V, 0.f, 1000.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisSlamDamage", "Slammed prop damage (0–1000)"),
			LOCTEXT("TelekinesisSlamDamageTip", "How much a slammed prop hurts everyone where it lands. 25 is the usual."),
			0.f, 1000.f, 1.f, [this] { return Working->Telekinesis.SlamDamage; }, [this](float V) { Working->Telekinesis.SlamDamage = FMath::Clamp(V, 0.f, 1000.f); },
			[this] { return Working->Extra == Telekinesis ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisPlayerHoldSeconds", "Holds a player for (1–60 seconds)"),
			LOCTEXT("TelekinesisPlayerHoldSecondsTip", "How long a lifted player or NPC is held before they drop by themselves. 3 is the usual."),
			1.f, 60.f, 0.1f, [this] { return Working->Telekinesis.PlayerHoldSeconds; }, [this](float V) { Working->Telekinesis.PlayerHoldSeconds = FMath::Clamp(V, 1.f, 60.f); },
			[this] { return Working->Extra == Telekinesis && Working->bExtraLiftPlayers ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisPlayerThrowDamage", "Thrown player damage (0–1000)"),
			LOCTEXT("TelekinesisPlayerThrowDamageTip", "How much being thrown hurts the player. 20 is the usual."),
			0.f, 1000.f, 1.f, [this] { return Working->Telekinesis.PlayerThrowDamage; }, [this](float V) { Working->Telekinesis.PlayerThrowDamage = FMath::Clamp(V, 0.f, 1000.f); },
			[this] { return Working->Extra == Telekinesis && Working->bExtraLiftPlayers ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisPlayerSlamDamage", "Slammed player damage (0–1000)"),
			LOCTEXT("TelekinesisPlayerSlamDamageTip", "How much being slammed down hurts the player. 25 is the usual."),
			0.f, 1000.f, 1.f, [this] { return Working->Telekinesis.PlayerSlamDamage; }, [this](float V) { Working->Telekinesis.PlayerSlamDamage = FMath::Clamp(V, 0.f, 1000.f); },
			[this] { return Working->Extra == Telekinesis && Working->bExtraLiftPlayers ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("TelekinesisChokeDamage", "Choke damage (0–1000)"),
			LOCTEXT("TelekinesisChokeDamageTip", "How much the choke hurts the player. 20 is the usual."),
			0.f, 1000.f, 1.f, [this] { return Working->Telekinesis.ChokeDamage; }, [this](float V) { Working->Telekinesis.ChokeDamage = FMath::Clamp(V, 0.f, 1000.f); },
			[this] { return Working->Extra == Telekinesis && Working->bExtraLiftPlayers ? EVisibility::Visible : EVisibility::Collapsed; });
		// Round 5 step 6: levitate's cap over the floor and its time.
		AddFloatWhen(LOCTEXT("ExtraMaxHeight", "Highest it floats (100–2000 cm)"),
			LOCTEXT("ExtraMaxHeightTip", "Levitate never floats higher than this over the floor (or water) below."),
			100.f, 2000.f, 10.f, [this] { return Working->ExtraMaxHeight; }, [this](float V) { Working->ExtraMaxHeight = FMath::Clamp(V, 100.f, 2000.f); },
			[this] { return Working->Extra == Levitate ? EVisibility::Visible : EVisibility::Collapsed; });
		AddFloatWhen(LOCTEXT("ExtraDuration", "How long it floats (1–30 s)"),
			LOCTEXT("ExtraDurationTip", "After this long the player drifts down and lands by themselves."),
			1.f, 30.f, 0.5f, [this] { return Working->ExtraDurationSeconds; }, [this](float V) { Working->ExtraDurationSeconds = FMath::Clamp(V, 1.f, 30.f); },
			[this] { return Working->Extra == Levitate ? EVisibility::Visible : EVisibility::Collapsed; });
		// Round 5 step 3: blink's reach and look.
		AddFloatWhen(LOCTEXT("ExtraRange", "Blink reach (3–30 m)"),
			LOCTEXT("ExtraRangeTip", "How far toward the crosshair the blink can take you, in cm from your eyes. Where the spot you aim at has no room, it lands at the nearest free spot short of it; it never goes through walls."),
			300.f, 3000.f, 10.f, [this] { return Working->ExtraRange; }, [this](float V) { Working->ExtraRange = FMath::Clamp(V, 300.f, 3000.f); },
			[this] { return Working->Extra == Blink ? EVisibility::Visible : EVisibility::Collapsed; });
		TArray<TPair<FName, FText>> Looks;
		Looks.Emplace(NAME_None, LOCTEXT("BlinkLookOverhead", "Overhead (staff raised, gone, a braced landing)"));
		Looks.Emplace(FName(FMantleWeaponDocument::BlinkLookName(EMantleWeaponDocBlinkLook::Curl)), LOCTEXT("BlinkLookCurl", "Curl (a hop curling into a ball)"));
		Looks.Emplace(FName(FMantleWeaponDocument::BlinkLookName(EMantleWeaponDocBlinkLook::Sink)), LOCTEXT("BlinkLookSink", "Sink (into the floor and back up)"));
		AddRowWhen(LOCTEXT("ExtraLook", "Blink look"),
			LOCTEXT("ExtraLookTip", "How the body leaves and arrives. Sink plays Overhead instead where the floor is a slope or something that moves."),
			MakeChoiceControl<FName>(Looks, [this] { return Working->ExtraLook; }, [this](FName Value) { Working->ExtraLook = Value; }),
			[this] { return Working->Extra == Blink ? EVisibility::Visible : EVisibility::Collapsed; });
		// Round 5 step 4: heal's amount.
		AddFloatWhen(LOCTEXT("ExtraHealAmount", "Health it gives back (1–1000)"),
			LOCTEXT("ExtraHealAmountTip", "Never past the player's maximum health. At full health Q does nothing (and the cooldown is not spent)."),
			1.f, 1000.f, 1.f, [this] { return Working->ExtraHeal; }, [this](float V) { Working->ExtraHeal = FMath::Clamp(V, 1.f, 1000.f); },
			[this] { return Working->Extra == Heal ? EVisibility::Visible : EVisibility::Collapsed; });
		// Round 5 step 5: the dash's distance.
		AddFloatWhen(LOCTEXT("ExtraDashDistance", "Dash distance (700–2500 cm)"),
			LOCTEXT("ExtraDashDistanceTip", "How far the dash goes, unless a wall stops it sooner. 1200 cm (12 m) by default."),
			700.f, 2500.f, 10.f, [this] { return Working->ExtraDashDistance; }, [this](float V) { Working->ExtraDashDistance = FMath::Clamp(V, 700.f, 2500.f); },
			[this] { return Working->Extra == Dash ? EVisibility::Visible : EVisibility::Collapsed; });
	}
	const bool bCanOverrideHandedness = IsFirearm(Working->Hold);
	AddToggleWhen(LOCTEXT("OverrideTwoHanded", "Change how many hands hold it"), LOCTEXT("OverrideTwoHandedTip", "Use this hold with one hand or both. The usual setting follows the hold."),
		[this] { return Working->bOverrideTwoHanded; }, [this](bool V) { Working->bOverrideTwoHanded = V; },
		[bCanOverrideHandedness] { return bCanOverrideHandedness ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });
	AddToggleWhen(LOCTEXT("TwoHanded", "Hold with both hands"), LOCTEXT("TwoHandedTip", "Choose a one-handed or two-handed grip for this firearm."),
		[this] { return Working->bTwoHanded; }, [this](bool V) { Working->bTwoHanded = V; },
		[this, bCanOverrideHandedness] { return bCanOverrideHandedness && Working->bOverrideTwoHanded ? EVisibility::Visible : EVisibility::Collapsed; }, [] { return true; });

	const TFunction<bool()> IsSweep = [this]
	{
		return EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Sweep;
	};
	const TFunction<bool()> IsProjectile = [this]
	{
		// #909: a staff's spells beside its beam take the projectile's numbers too.
		return EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Projectile
			|| (Working->Hold == EMantleWeaponHold::Staff && Working->bSpellsBesideBeam && EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Beam);
	};
	const TFunction<bool()> HoldThrowsItsModel = [this]
	{
		return HoldInfo(Working->Hold).Actions.Contains(EMantleWeaponDocAction::Throw);
	};
	const TFunction<EVisibility()> ShowThrownCleanup = [this, IsProjectile, HoldThrowsItsModel]
	{
		// Throwing holds derive this from their action. Let creators clear the legacy-invalid true value on other holds,
		// but do not offer a choice that the document validator rejects.
		return IsProjectile() && !HoldThrowsItsModel() && Working->Projectile.bThrown
			? EVisibility::Visible : EVisibility::Collapsed;
	};
	// A hold that throws its own model (the throwable) sticks and can be picked up with no choice to make, flies as itself and
	// carries no blast: none of those rows are offered.
	const TFunction<EVisibility()> ShowThrownProjectileChoice = [IsProjectile, HoldThrowsItsModel]
	{
		return IsProjectile() && !HoldThrowsItsModel() ? EVisibility::Visible : EVisibility::Collapsed;
	};
	const TFunction<EVisibility()> ShowPickup = [this, IsProjectile, HoldThrowsItsModel]
	{
		const bool bAllowed = EffectiveResource(*Working) == EMantleWeaponDocResource::Quiver;
		// Keep an existing invalid true value visible so it can be cleared before Create.
		return IsProjectile() && !HoldThrowsItsModel() && (bAllowed || Working->Projectile.bPickup)
			? EVisibility::Visible : EVisibility::Collapsed;
	};
	AddHeading(LOCTEXT("AttackDetailHeading", "Attack details"));
	AddFloatWhen(LOCTEXT("SweepReach", "Swing reach (30–400 cm)"), LOCTEXT("SweepReachTip", "How far the melee attack reaches. Choose a value from 30 to 400 cm."), 30.f, 400.f, 1.f,
		[this] { return Working->Sweep.Reach; }, [this](float V) { Working->Sweep.Reach = FMath::Clamp(V, 30.f, 400.f); },
		[this, IsSweep] { return IsSweep() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddIntWhen(LOCTEXT("ComboCount", "Combo steps"), LOCTEXT("ComboCountTip", "How many attacks chain together (1 to 5)."), 1, 5,
		[this] { return Working->Sweep.ComboCount; }, [this](int32 V) { Working->Sweep.ComboCount = FMath::Clamp(V, 1, 5); },
		[this, IsSweep] { return IsSweep() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("HeavyMultiplier", "Heavy attack multiplier"), LOCTEXT("HeavyMultiplierTip", "How much stronger the heavy attack is than a regular hit (1 to 5)."), 1.f, 5.f, 0.1f,
		[this] { return Working->Sweep.HeavyMultiplier; }, [this](float V) { Working->Sweep.HeavyMultiplier = FMath::Clamp(V, 1.f, 5.f); },
		[this, IsSweep] { return IsSweep() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddRowWhen(LOCTEXT("SweepStart", "Swing starts at"), LOCTEXT("SweepStartTip", "Choose the point where the sweep begins, or use the hold's usual points."),
		MakeChoiceControl<FName>(SocketChoices, [this] { return Working->Sweep.EdgeBase; }, [this](FName V) { Working->Sweep.EdgeBase = V; }),
		[this, IsSweep] { return IsSweep() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddRowWhen(LOCTEXT("SweepEnd", "Swing ends at"), LOCTEXT("SweepEndTip", "Choose the point where the sweep ends, or use the hold's usual points."),
		MakeChoiceControl<FName>(SocketChoices, [this] { return Working->Sweep.EdgeTip; }, [this](FName V) { Working->Sweep.EdgeTip = V; }),
		[this, IsSweep] { return IsSweep() ? EVisibility::Visible : EVisibility::Collapsed; });

	AddFloatWhen(LOCTEXT("ProjectileSpeed", "Projectile speed (cm/s)"), LOCTEXT("ProjectileSpeedTip", "How quickly the projectile travels (100 to 30000 cm/s)."), 100.f, 30000.f, 100.f,
		[this] { return Working->Projectile.Speed; }, [this](float V) { Working->Projectile.Speed = FMath::Clamp(V, 100.f, 30000.f); },
		[this, IsProjectile] { return IsProjectile() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("ProjectileGravity", "Projectile gravity"), LOCTEXT("ProjectileGravityTip", "Zero flies straight. One uses usual gravity; larger values fall faster (0 to 3)."), 0.f, 3.f, 0.1f,
		[this] { return Working->Projectile.Gravity; }, [this](float V) { Working->Projectile.Gravity = FMath::Clamp(V, 0.f, 3.f); },
		[this, IsProjectile] { return IsProjectile() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("BlastRadius", "Blast radius (0–2000 cm)"), LOCTEXT("BlastRadiusTip", "Zero means the projectile only hits what it touches."), 0.f, 2000.f, 10.f,
		[this] { return Working->Projectile.BlastRadius; }, [this](float V) { Working->Projectile.BlastRadius = FMath::Clamp(V, 0.f, 2000.f); },
		ShowThrownProjectileChoice);
	// A throwable may explode (a grenade): a choice with its blast radius and fuse. It goes off when its fuse runs out or the moment
	// it hits someone, everyone sees and hears it, and it is used up (it neither sticks nor is picked up).
	const TFunction<bool()> IsThrowable = [this, IsProjectile] { return IsProjectile() && Working->Hold == EMantleWeaponHold::Throwable; };
	const TFunction<EVisibility()> ShowExplodes = [IsThrowable] { return IsThrowable() ? EVisibility::Visible : EVisibility::Collapsed; };
	const TFunction<EVisibility()> ShowExplodeNumbers = [this, IsThrowable]
	{
		return IsThrowable() && Working->Projectile.BlastRadius > 0.f ? EVisibility::Visible : EVisibility::Collapsed;
	};
	AddToggleWhen(LOCTEXT("Explodes", "Explodes (a grenade)"), LOCTEXT("ExplodesTip", "It bounces, then explodes when its fuse runs out or when it hits someone. Everyone nearby is hurt, and the weapon is used up."),
		[this] { return Working->Projectile.BlastRadius > 0.f; },
		[this](bool V)
		{
			if (!V)
			{
				Working->Projectile.BlastRadius = 0.f;
				return;
			}
			// A thrown weapon explodes or leaves fire, not both.
			Working->Projectile.LingerSeconds = 0.f;
			if (Working->Projectile.BlastRadius <= 0.f)
			{
				Working->Projectile.BlastRadius = 450.f;
			}
			// A grenade is lobbed: the knife's flat, fast flight is not what a creator wants for one.
			if (Working->Projectile.Speed > 2500.f)
			{
				Working->Projectile.Speed = 1800.f;
				Working->Projectile.Gravity = 1.f;
			}
		},
		ShowExplodes, [] { return true; });
	AddFloatWhen(LOCTEXT("ExplosionRadius", "Explosion radius (10–2000 cm)"), LOCTEXT("ExplosionRadiusTip", "How far the explosion reaches. Damage is full close in and fades toward the edge."), 10.f, 2000.f, 10.f,
		[this] { return Working->Projectile.BlastRadius; }, [this](float V) { Working->Projectile.BlastRadius = FMath::Clamp(V, 10.f, 2000.f); },
		ShowExplodeNumbers);
	AddFloatWhen(LOCTEXT("Fuse", "Fuse (0.1–30 seconds)"), LOCTEXT("FuseTip", "How long after it leaves the hand it explodes. Hitting someone sets it off at once."), 0.1f, 30.f, 0.1f,
		[this] { return Working->Projectile.FuseSeconds; }, [this](float V) { Working->Projectile.FuseSeconds = FMath::Clamp(V, 0.1f, 30.f); },
		ShowExplodeNumbers);
	// A throwable may leave fire where it lands (a molotov): a choice with the fire's radius, how long it burns and how much it hurts.
	const TFunction<EVisibility()> ShowFireNumbers = [this, IsThrowable]
	{
		return IsThrowable() && Working->Projectile.LingerSeconds > 0.f ? EVisibility::Visible : EVisibility::Collapsed;
	};
	AddToggleWhen(LOCTEXT("LeavesFire", "Leaves fire where it lands (a molotov)"), LOCTEXT("LeavesFireTip", "It breaks where it lands and leaves a burning area that hurts everyone standing in it, then burns out. The weapon is used up."),
		[this] { return Working->Projectile.LingerSeconds > 0.f; },
		[this](bool V)
		{
			if (!V)
			{
				Working->Projectile.LingerSeconds = 0.f;
				return;
			}
			// A thrown weapon explodes or leaves fire, not both.
			Working->Projectile.BlastRadius = 0.f;
			Working->Projectile.LingerSeconds = 6.f;
			if (Working->Projectile.Speed > 2500.f)
			{
				Working->Projectile.Speed = 1400.f;
				Working->Projectile.Gravity = 1.f;
			}
		},
		ShowExplodes, [] { return true; });
	AddFloatWhen(LOCTEXT("FireRadius", "Fire radius (10–2000 cm)"), LOCTEXT("FireRadiusTip", "How far the fire spreads from where it lands."), 10.f, 2000.f, 10.f,
		[this] { return Working->Projectile.LingerRadius; }, [this](float V) { Working->Projectile.LingerRadius = FMath::Clamp(V, 10.f, 2000.f); },
		ShowFireNumbers);
	AddFloatWhen(LOCTEXT("FireSeconds", "Fire lasts (0.1–30 seconds)"), LOCTEXT("FireSecondsTip", "How long the fire burns before it goes out."), 0.1f, 30.f, 0.1f,
		[this] { return Working->Projectile.LingerSeconds; }, [this](float V) { Working->Projectile.LingerSeconds = FMath::Clamp(V, 0.1f, 30.f); },
		ShowFireNumbers);
	AddFloatWhen(LOCTEXT("FireDamage", "Fire damage per second (0–1000)"), LOCTEXT("FireDamageTip", "Damage each second to everyone standing in the fire."), 0.f, 1000.f, 1.f,
		[this] { return Working->Projectile.LingerDamagePerSecond; }, [this](float V) { Working->Projectile.LingerDamagePerSecond = FMath::Clamp(V, 0.f, 1000.f); },
		ShowFireNumbers);
	AddToggleWhen(LOCTEXT("Thrown", "Throw the weapon model itself"), LOCTEXT("ThrownTip", "This is only valid for spear and throwable holds; their throw action already uses the weapon model."),
		[this] { return Working->Projectile.bThrown; }, [this](bool V) { Working->Projectile.bThrown = V; }, ShowThrownCleanup, [] { return true; });
	AddToggleWhen(LOCTEXT("Stick", "Stick to what it hits"), LOCTEXT("StickTip", "Keep the projectile attached to the surface it hits."),
		[this] { return Working->Projectile.bStick; }, [this](bool V) { Working->Projectile.bStick = V; },
		ShowThrownProjectileChoice, [] { return true; });
	AddToggleWhen(LOCTEXT("Pickup", "Let players pick it up"), LOCTEXT("PickupTip", "Allow the projectile to be picked up after it lands."),
		[this] { return Working->Projectile.bPickup; }, [this](bool V) { Working->Projectile.bPickup = V; }, ShowPickup, [] { return true; });
	// #905: the round or arrow that flies (a launcher's rocket, a creator's arrow); Create copies it beside the weapon as it does an extra
	// part's model. A hold that throws its own model flies as itself, so it is not offered there.
	AddRowWhen(LOCTEXT("ProjectileModel", "Round or arrow model"), LOCTEXT("ProjectileModelTip", "Optional. The 3D model that flies when the weapon fires: a launcher's rocket or grenade, a bow's arrow. Leave empty for the usual look."),
		MakeMeshOrSoundPicker([this] { return Working->Projectile.Model.ToSoftObjectPath(); },
			[this](const FSoftObjectPath& Path) { Working->Projectile.Model = Path; }, false),
		ShowThrownProjectileChoice);

	const TFunction<bool()> IsBeam = [this] { return EffectiveDelivery(*Working) == EMantleWeaponDocDelivery::Beam; };
	AddFloatWhen(LOCTEXT("BeamTickRate", "Beam damage checks per second"), LOCTEXT("BeamTickRateTip", "How often the held beam checks for a hit (1 to 30 times per second)."), 1.f, 30.f, 1.f,
		[this] { return Working->Beam.TickRate; }, [this](float V) { Working->Beam.TickRate = FMath::Clamp(V, 1.f, 30.f); },
		[this, IsBeam] { return IsBeam() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("BeamDamage", "Beam damage per second"), LOCTEXT("BeamDamageTip", "Damage dealt each second while the beam hits a target."), 0.f, 1000.f, 1.f,
		[this] { return Working->Beam.DamagePerSecond; }, [this](float V) { Working->Beam.DamagePerSecond = FMath::Clamp(V, 0.f, 1000.f); },
		[this, IsBeam] { return IsBeam() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("BeamMaxSeconds", "Maximum beam time (0.1–30 seconds)"), LOCTEXT("BeamMaxSecondsTip", "How long one beam can stay active."), 0.1f, 30.f, 0.1f,
		[this] { return Working->Beam.MaxSeconds; }, [this](float V) { Working->Beam.MaxSeconds = FMath::Clamp(V, 0.1f, 30.f); },
		[this, IsBeam] { return IsBeam() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("BeamRadius", "Beam thickness (0–200 cm)"), LOCTEXT("BeamRadiusTip", "How far from its center line the beam hits, in cm. Zero is a thin line, like a laser; a larger value is a wide stream, like a flamethrower's."), 0.f, 200.f, 1.f,
		[this] { return Working->Beam.Radius; }, [this](float V) { Working->Beam.Radius = FMath::Clamp(V, 0.f, 200.f); },
		[this, IsBeam] { return IsBeam() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("BeamRange", "Beam reach (0 = maximum range; otherwise 100–100000 cm)"), LOCTEXT("BeamRangeTip", "How far the beam reaches. A flamethrower reaches a few meters, a laser much further. Choose zero to use the maximum range above, or a value from 100 to 100000 cm."), 0.f, 100000.f, 100.f,
		[this] { return Working->Beam.Range; }, [this](float V) { Working->Beam.Range = V == 0.f ? 0.f : FMath::Clamp(V, 100.f, 100000.f); },
		[this, IsBeam] { return IsBeam() ? EVisibility::Visible : EVisibility::Collapsed; });

	const TFunction<bool()> UsesCharges = [this] { return EffectiveResource(*Working) == EMantleWeaponDocResource::Charges; };
	AddIntWhen(LOCTEXT("StaffCharges", "Casts it holds (1–100)"), LOCTEXT("StaffChargesTip", "How many casts the staff can make before it runs dry. Each cast uses one."), 1, 100,
		[this] { return Working->Charges.Count; }, [this](int32 V) { Working->Charges.Count = FMath::Clamp(V, 1, 100); },
		[this, UsesCharges] { return UsesCharges() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("StaffRefill", "Seconds to get one cast back (0.1–600)"), LOCTEXT("StaffRefillTip", "How long the staff takes to give back one used cast, while you are not casting."), 0.1f, 600.f, 0.1f,
		[this] { return Working->Charges.RefillSeconds; }, [this](float V) { Working->Charges.RefillSeconds = FMath::Clamp(V, 0.1f, 600.f); },
		[this, UsesCharges] { return UsesCharges() ? EVisibility::Visible : EVisibility::Collapsed; });
	AddFloatWhen(LOCTEXT("BowStringRadius", "Bow string thickness (cm)"), LOCTEXT("BowStringRadiusTip", "The visible width of the bow string."), 0.1f, 10.f, 0.1f,
		[this] { return Working->BowStringRadiusCm; }, [this](float V) { Working->BowStringRadiusCm = FMath::Clamp(V, 0.1f, 10.f); },
		[this] { return Working->Hold == EMantleWeaponHold::Bow ? EVisibility::Visible : EVisibility::Collapsed; });

	Rows->AddSlot().AutoHeight().Padding(0.f, 14.f, 0.f, 4.f)
	[
		SNew(SButton)
		.Text(LOCTEXT("UsualNumbers", "Go back to the usual attack numbers"))
		.OnClicked_Lambda([this]
		{
			Working->Tuning = DefaultTuning(Working->Hold);
			return FReply::Handled();
		})
	];
	return SNew(SScrollBox)+SScrollBox::Slot()[Rows];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakePartsAndSoundStep()
{
	using namespace MantleWeaponBuilderPanelPrivate;
	const TArray<TPair<EMantleWeaponSourcePartRole, FText>> PartChoices = PartRoleChoices(Working->Hold);
	// An attachment's effect is an element's held effect (#904).
	TArray<TPair<EMantleWeaponSourceStyle, FText>> Styles = AllStyles();
	Styles.RemoveAll([](const TPair<EMantleWeaponSourceStyle, FText>& Style) { return !FMantleWeaponDocument::IsElement(static_cast<EMantleWeaponDocEffects>(Style.Key)); });
	TArray<TPair<FName, FText>> Sockets;
	Sockets.Emplace(NAME_None, LOCTEXT("AttachmentRoot", "Weapon root"));
	for (const FMantleBuilderPointRole& Role : Kind->GetRoles())
	{
		Sockets.Emplace(Role.Role, FriendlyRoleLabel(Role, Working->Hold));
	}

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	auto AddHeading = [&Rows](const FText& Text)
	{
		Rows->AddSlot().AutoHeight().Padding(0.f, 12.f, 0.f, 4.f)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle")).Text(Text)
		];
	};
	auto AddText = [&Rows](const FText& Text)
	{
		Rows->AddSlot().AutoHeight().Padding(0.f, 2.f, 0.f, 6.f)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(Text)
		];
	};
	auto AddRow = [&Rows](const FText& Label, const FText& Tip, const TSharedRef<SWidget>& Control)
	{
		Rows->AddSlot().AutoHeight()[MakeRow(Label, Tip, Control)];
	};

	AddHeading(LOCTEXT("MovingPartsHeading", "Moving parts"));
	AddText(LOCTEXT("MovingPartsHelp", "Add the model for a magazine, a round or shell, or an arrow. Leave the timing on its usual setting unless the part should appear during different actions."));
	if (PartChoices.IsEmpty())
	{
		AddText(LOCTEXT("NoMovingParts", "This weapon type has no separate magazine, round or arrow parts."));
	}
	else
	{
		for (int32 PartIndex = 0; PartIndex < Working->Parts.Num(); ++PartIndex)
		{
			const int32 Index = PartIndex;
			TArray<EMantleWeaponSourceAction> ActionsForPart;
			for (const auto& Choice : PartChoices)
			{
				for (const EMantleWeaponSourceAction Action : PartActionChoices(Working->Hold, Choice.Key))
				{
					ActionsForPart.AddUnique(Action);
				}
			}
			TSharedRef<SWrapBox> ActionWidgets = SNew(SWrapBox).UseAllottedSize(true);
			for (const EMantleWeaponSourceAction Action : ActionsForPart)
			{
				ActionWidgets->AddSlot().Padding(8.f, 2.f)
				[
					SNew(SBox)
					.Visibility_Lambda([this, Index, Action]
					{
						return Working->Parts.IsValidIndex(Index)
							&& PartActionChoices(Working->Hold, Working->Parts[Index].Role).Contains(Action)
							? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this, Index, Action]
						{
							return Working->Parts.IsValidIndex(Index) && Working->Parts[Index].ShownDuring.Contains(Action)
								? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
						.OnCheckStateChanged_Lambda([this, Index, Action](ECheckBoxState State)
						{
							if (!Working->Parts.IsValidIndex(Index)) return;
							FMantleWeaponSourcePart& Part = Working->Parts[Index];
							if (State == ECheckBoxState::Checked) Part.ShownDuring.AddUnique(Action);
							else Part.ShownDuring.Remove(Action);
							if (Part.ShownDuring.IsEmpty()) Part.ShownDuring = DefaultPartActions(Working->Hold, Part.Role);
						})
						[
							SNew(STextBlock).Text(PartActionLabel(Action))
						]
					]
				];
			}
			Rows->AddSlot().AutoHeight().Padding(0.f, 6.f, 0.f, 8.f)
			[
				SNew(SBorder).Padding(10.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeRow(LOCTEXT("PartRole", "Part type"), LOCTEXT("PartRoleTip", "Choose where this separate model is used."),
							MakeChoiceControl<EMantleWeaponSourcePartRole>(PartChoices,
								[this, Index, PartChoices] { return Working->Parts.IsValidIndex(Index) ? Working->Parts[Index].Role : PartChoices[0].Key; },
								[this, Index](EMantleWeaponSourcePartRole Role)
								{
									if (!Working->Parts.IsValidIndex(Index)) return;
									FMantleWeaponSourcePart& Part = Working->Parts[Index];
									Part.Role = Role;
									Part.ShownDuring.Reset();
								}))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.f)
						[
							MakeMeshOrSoundPicker(
								[this, Index] { return Working->Parts.IsValidIndex(Index) ? Working->Parts[Index].Model.ToSoftObjectPath() : FSoftObjectPath(); },
								[this, Index](const FSoftObjectPath& Path) { if (Working->Parts.IsValidIndex(Index)) Working->Parts[Index].Model = Path; },
								false)
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(8.f, 0.f, 0.f, 0.f)
						[
							SNew(SButton)
							.Text(LOCTEXT("RemovePart", "Remove"))
							.OnClicked_Lambda([this, Index]
							{
								if (Working->Parts.IsValidIndex(Index))
								{
									Working->Parts.RemoveAt(Index);
									if (Flow.IsValid()) Flow->Refresh();
								}
								return FReply::Handled();
							})
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity_Lambda([this, Index]
						{
							return Working->Parts.IsValidIndex(Index) && Working->Parts[Index].Model.IsNull()
								? FSlateColor(WarnColor()) : FSlateColor::UseSubduedForeground();
						})
						.Text_Lambda([this, Index]
						{
							return Working->Parts.IsValidIndex(Index) && Working->Parts[Index].Model.IsNull()
								? LOCTEXT("PartNeedsModel", "Choose a model for this part, or remove it before creating the weapon.")
								: LOCTEXT("PartModelHelp", "The part is placed in the same model space as the weapon.");
						})
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
					[
						MakeRow(LOCTEXT("PartPosition", "Position (cm)"), LOCTEXT("PartPositionTip", "Where the stowed part sits relative to the weapon model."),
							MakeVectorControl(
								[this, Index] { return Working->Parts.IsValidIndex(Index) ? Working->Parts[Index].InBody.GetLocation() : FVector::ZeroVector; },
								[this, Index](const FVector& Value) { if (Working->Parts.IsValidIndex(Index)) Working->Parts[Index].InBody.SetLocation(Value); },
								-1000.f, 1000.f, 1.f))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
					[
						MakeRow(LOCTEXT("PartRotation", "Rotation (°)"), LOCTEXT("PartRotationTip", "Turn the stowed part around its own position."),
							MakeVectorControl(
								[this, Index]
								{
									if (!Working->Parts.IsValidIndex(Index)) return FVector::ZeroVector;
									const FRotator Rotation = Working->Parts[Index].InBody.GetRotation().Rotator();
									return FVector(Rotation.Pitch, Rotation.Yaw, Rotation.Roll);
								},
								[this, Index](const FVector& Value)
								{
									if (Working->Parts.IsValidIndex(Index)) Working->Parts[Index].InBody.SetRotation(FRotator(Value.X, Value.Y, Value.Z).Quaternion());
								},
								-180.f, 180.f, 1.f))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
					[
						MakeRow(LOCTEXT("PartScale", "Size"), LOCTEXT("PartScaleTip", "Resize this part without changing the main weapon model."),
							MakeVectorControl(
								[this, Index] { return Working->Parts.IsValidIndex(Index) ? Working->Parts[Index].InBody.GetScale3D() : FVector::OneVector; },
								[this, Index](const FVector& Value)
								{
									if (Working->Parts.IsValidIndex(Index)) Working->Parts[Index].InBody.SetScale3D(Value);
								},
								0.01f, 100.f, 0.01f))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
					[
						SNew(SBox)
						.Visibility_Lambda([this, Index]
						{
							return Working->Parts.IsValidIndex(Index) && !PartActionChoices(Working->Hold, Working->Parts[Index].Role).IsEmpty()
								? EVisibility::Visible : EVisibility::Collapsed;
						})
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(SCheckBox)
								.IsChecked_Lambda([this, Index]
								{
									return Working->Parts.IsValidIndex(Index) && Working->Parts[Index].ShownDuring.IsEmpty()
										? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
								})
								.OnCheckStateChanged_Lambda([this, Index](ECheckBoxState State)
								{
									if (!Working->Parts.IsValidIndex(Index)) return;
									FMantleWeaponSourcePart& Part = Working->Parts[Index];
									if (State == ECheckBoxState::Checked) Part.ShownDuring.Reset();
									else if (Part.ShownDuring.IsEmpty()) Part.ShownDuring = DefaultPartActions(Working->Hold, Part.Role);
								})
								[
									SNew(STextBlock).Text(LOCTEXT("UseUsualPartTiming", "Use this hold's usual loading or drawing timing"))
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
							[
								SNew(SBox)
								.Visibility_Lambda([this, Index]
								{
									return Working->Parts.IsValidIndex(Index) && !Working->Parts[Index].ShownDuring.IsEmpty()
										? EVisibility::Visible : EVisibility::Collapsed;
								})
								[
									SNew(SVerticalBox)
									+ SVerticalBox::Slot().AutoHeight()
									[
										SNew(STextBlock).Text(LOCTEXT("PartCustomTiming", "Show during:"))
									]
									+ SVerticalBox::Slot().AutoHeight()
									[
										ActionWidgets
									]
								]
							]
						]
					]
				]
			];
		}

		Rows->AddSlot().AutoHeight().Padding(0.f, 4.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("AddMovingPart", "Add moving part"))
			.IsEnabled_Lambda([this] { return Working->Parts.Num() < 16; })
			.OnClicked_Lambda([this, PartChoices]
			{
				if (Working->Parts.Num() < 16 && !PartChoices.IsEmpty())
				{
					Working->Parts.AddDefaulted_GetRef().Role = PartChoices[0].Key;
					if (Flow.IsValid()) Flow->Refresh();
				}
				return FReply::Handled();
			})
		];
	}

	{
		// A skeletal model's slots, or a static (rigid) model's.
		const TArray<FName> PaintMaterials = MantleWeaponBuilderLogic::MaterialSlotNames(LoadModel());
		if (PaintMaterials.Num() > 0)
		{
			AddHeading(LOCTEXT("PaintableHeading", "Paintable parts"));
			AddText(LOCTEXT("PaintableHelp", "Tick the material slots a player or a script can recolor. Ticked parts take one color; every other slot keeps your own material and texture."));
			for (int32 PaintSlot = 0; PaintSlot < PaintMaterials.Num() && PaintSlot < FMantlePlaceLimits::MaxWeaponMaterials; ++PaintSlot)
			{
				const int32 Slot = PaintSlot;
				const FName SlotName = PaintMaterials[Slot];
				Rows->AddSlot().AutoHeight().Padding(0.f, 1.f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this, Slot] { return Working->PaintSlots.Contains(Slot) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this, Slot](ECheckBoxState State)
					{
						if (State == ECheckBoxState::Checked) Working->PaintSlots.AddUnique(Slot);
						else Working->PaintSlots.Remove(Slot);
					})
					[
						SNew(STextBlock).Text(FText::Format(LOCTEXT("PaintableSlot", "Slot {0}: {1}"), FText::AsNumber(Slot), FText::FromName(SlotName)))
					]
				];
			}
		}
	}

	if (!Working->Model.IsNull())
	{
		AddHeading(LOCTEXT("FixedDetailsHeading", "Details, attachment options and effects"));
		AddText(LOCTEXT("FixedDetailsHelp", "Add a model detail, a built-in effect, or both. Place it on the weapon root or at one of the points you placed earlier."));
		AddText(LOCTEXT("AttachmentNameRules", "Each detail name must be different. Use letters, numbers and underscores only; spaces and punctuation are not allowed."));
		for (int32 AttachmentIndex = 0; AttachmentIndex < Working->Attachments.Num(); ++AttachmentIndex)
		{
			const int32 Index = AttachmentIndex;
			Rows->AddSlot().AutoHeight().Padding(0.f, 6.f, 0.f, 8.f)
			[
			SNew(SBorder).Padding(10.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeRow(LOCTEXT("AttachmentName", "Detail name"), LOCTEXT("AttachmentNameTip", "Use a unique name made only of letters, numbers and underscores, such as Scope_Ring. Spaces and punctuation are not allowed."),
						SNew(SEditableTextBox)
						.HintText(LOCTEXT("AttachmentNameHint", "e.g. Scope_Ring"))
						.Text_Lambda([this, Index] { return Working->Attachments.IsValidIndex(Index) ? FText::FromString(Working->Attachments[Index].Name) : FText::GetEmpty(); })
						.OnTextChanged_Lambda([this, Index](const FText& Value)
						{
							if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].Name = Value.ToString().Left(64);
						}))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					MakeRow(LOCTEXT("AttachmentPoint", "Attach at"), LOCTEXT("AttachmentPointTip", "Choose one of this weapon's placed points, or leave it on the weapon root."),
						MakeChoiceControl<FName>(Sockets,
							[this, Index] { return Working->Attachments.IsValidIndex(Index) ? Working->Attachments[Index].Socket : NAME_None; },
							[this, Index](FName Socket) { if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].Socket = Socket; }))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this, Index] { return Working->Attachments.IsValidIndex(Index) && Working->Attachments[Index].bEffect ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this, Index](ECheckBoxState State) { if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].bEffect = State == ECheckBoxState::Checked; })
					[
						SNew(STextBlock).Text(LOCTEXT("AttachmentHasEffect", "Add a built-in effect"))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
				[
					SNew(SBox).Visibility_Lambda([this, Index] { return Working->Attachments.IsValidIndex(Index) && !Working->Attachments[Index].Model.IsNull() ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						SNew(STextBlock).AutoWrapText(true)
						.Text_Lambda([this, Index]
						{
							if (!Working->Attachments.IsValidIndex(Index)) return FText::GetEmpty();
							return Working->Attachments[Index].bEffect
								? LOCTEXT("AttachmentModelAndEffectSet", "Model and effect selected.")
								: LOCTEXT("AttachmentModelSet", "Model selected. You can also add an effect above.");
						})
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f)
				[
					SNew(SBox).Visibility_Lambda([this, Index]
					{
						return Working->Attachments.IsValidIndex(Index) && Working->Attachments[Index].Model.IsNull() && !Working->Attachments[Index].bEffect
							? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(WarnColor())
							.Text(LOCTEXT("AttachmentNeedsVisual", "Choose a model or add a built-in effect before creating the weapon."))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					MakeRow(LOCTEXT("AttachmentModel", "3D model"), LOCTEXT("AttachmentModelTip", "Optional when you add a built-in effect. Choose a mesh for a fixed model detail."),
						MakeMeshOrSoundPicker(
							[this, Index] { return Working->Attachments.IsValidIndex(Index) ? Working->Attachments[Index].Model.ToSoftObjectPath() : FSoftObjectPath(); },
							[this, Index](const FSoftObjectPath& Path) { if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].Model = Path; },
							false))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					SNew(SBox).Visibility_Lambda([this, Index] { return Working->Attachments.IsValidIndex(Index) && Working->Attachments[Index].bEffect ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						MakeRow(LOCTEXT("AttachmentEffect", "Effect style"), LOCTEXT("AttachmentEffectTip", "Choose the built-in effect to show at this point."),
							MakeChoiceControl<EMantleWeaponSourceStyle>(Styles,
								[this, Index] { return Working->Attachments.IsValidIndex(Index) ? Working->Attachments[Index].Effect : EMantleWeaponSourceStyle::Generic; },
								[this, Index](EMantleWeaponSourceStyle Style) { if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].Effect = Style; }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					MakeRow(LOCTEXT("AttachmentPosition", "Position (cm)"), LOCTEXT("AttachmentPositionTip", "Offset from the weapon root or selected point."),
						MakeVectorControl(
							[this, Index] { return Working->Attachments.IsValidIndex(Index) ? Working->Attachments[Index].RelativeTransform.GetLocation() : FVector::ZeroVector; },
							[this, Index](const FVector& Value) { if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].RelativeTransform.SetLocation(Value); },
							-1000.f, 1000.f, 1.f))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					MakeRow(LOCTEXT("AttachmentRotation", "Rotation (°)"), LOCTEXT("AttachmentRotationTip", "Pitch, yaw and roll from the weapon root or selected point."),
						MakeVectorControl(
							[this, Index]
							{
								return Working->Attachments.IsValidIndex(Index)
									? FVector(Working->Attachments[Index].RelativeTransform.GetRotation().Rotator().Pitch,
										Working->Attachments[Index].RelativeTransform.GetRotation().Rotator().Yaw,
										Working->Attachments[Index].RelativeTransform.GetRotation().Rotator().Roll)
									: FVector::ZeroVector;
							},
							[this, Index](const FVector& Value)
							{
								if (Working->Attachments.IsValidIndex(Index))
								{
									FTransform& Transform = Working->Attachments[Index].RelativeTransform;
									Transform.SetRotation(FRotator(Value.X, Value.Y, Value.Z).Quaternion());
								}
							},
							-180.f, 180.f, 1.f))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					MakeRow(LOCTEXT("AttachmentScale", "Size"), LOCTEXT("AttachmentScaleTip", "Scale each model axis. Values must stay above zero."),
						MakeVectorControl(
							[this, Index] { return Working->Attachments.IsValidIndex(Index) ? Working->Attachments[Index].RelativeTransform.GetScale3D() : FVector::OneVector; },
							[this, Index](const FVector& Value)
							{
								if (Working->Attachments.IsValidIndex(Index))
								{
									Working->Attachments[Index].RelativeTransform.SetScale3D(FVector(
										FMath::Clamp(Value.X, 0.01, 100.0), FMath::Clamp(Value.Y, 0.01, 100.0), FMath::Clamp(Value.Z, 0.01, 100.0)));
								}
							},
							0.01f, 100.f, 0.01f))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					MakeAttachmentOptionRows(Working.Get(), Index, [this] { if (Flow.IsValid()) Flow->Refresh(); })
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this, Index] { return Working->Attachments.IsValidIndex(Index) && Working->Attachments[Index].bHidden ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this, Index](ECheckBoxState State) { if (Working->Attachments.IsValidIndex(Index)) Working->Attachments[Index].bHidden = State == ECheckBoxState::Checked; })
						[
							SNew(STextBlock).Text(LOCTEXT("AttachmentHidden", "Start hidden"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("RemoveAttachment", "Remove"))
						.OnClicked_Lambda([this, Index]
						{
							if (Working->Attachments.IsValidIndex(Index))
							{
								Working->Attachments.RemoveAt(Index);
								if (Flow.IsValid()) Flow->Refresh();
							}
							return FReply::Handled();
						})
					]
				]
			]
			];
		}
		Rows->AddSlot().AutoHeight().Padding(0.f, 4.f)
		[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("AddModelDetail", "Add model detail"))
			.IsEnabled_Lambda([this] { return Working->Attachments.Num() < 48; })
			.OnClicked_Lambda([this]
			{
				if (Working->Attachments.Num() < 48)
				{
					FMantleWeaponSourceAttachment& Attachment = Working->Attachments.AddDefaulted_GetRef();
					Attachment.Name = FString::Printf(TEXT("Detail_%d"), Working->Attachments.Num());
					Attachment.bEffect = false;
					if (Flow.IsValid()) Flow->Refresh();
				}
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SButton)
			.Text(LOCTEXT("AddEffect", "Add built-in effect"))
			.IsEnabled_Lambda([this] { return Working->Attachments.Num() < 48; })
			.OnClicked_Lambda([this]
			{
				if (Working->Attachments.Num() < 48)
				{
					FMantleWeaponSourceAttachment& Attachment = Working->Attachments.AddDefaulted_GetRef();
					Attachment.Name = FString::Printf(TEXT("Effect_%d"), Working->Attachments.Num());
					Attachment.bEffect = true;
					Attachment.Effect = EMantleWeaponSourceStyle::Generic;
					if (Flow.IsValid()) Flow->Refresh();
				}
				return FReply::Handled();
			})
		]
		];
	}
	else
	{
		AddHeading(LOCTEXT("FixedDetailsHeading", "Details, attachment options and effects"));
		AddText(LOCTEXT("NoWeaponBodyForDetails", "Choose your weapon's 3D model first: fixed models and effects attach to it."));
	}

	AddHeading(LOCTEXT("SoundHeading", "Sounds"));
	AddText(LOCTEXT("SoundHelp", "Leave a sound empty to use the usual sound for this weapon type. Sound triggers are optional; blank uses the normal attack trigger."));
	AddRow(LOCTEXT("AttackSound", "Fire or attack sound"), LOCTEXT("AttackSoundTip", "Pick a Sound Wave to use for this weapon's attack."),
		MakeMeshOrSoundPicker(
			[this] { return Working->FireSound.ToSoftObjectPath(); },
			[this](const FSoftObjectPath& Path) { Working->FireSound = Path; },
			true));
	AddRow(LOCTEXT("SuppressedSound", "Quieter attack sound"), LOCTEXT("SuppressedSoundTip", "Optional sound used while the weapon is suppressed."),
		MakeMeshOrSoundPicker(
			[this] { return Working->FireSuppressedSound.ToSoftObjectPath(); },
			[this](const FSoftObjectPath& Path) { Working->FireSuppressedSound = Path; },
			true));
	Rows->AddSlot().AutoHeight().Padding(0.f, 3.f)
	[
		SNew(SCheckBox)
		.IsChecked_Lambda([this] { return Working->bSuppressed ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { Working->bSuppressed = State == ECheckBoxState::Checked; })
		[
			SNew(STextBlock).Text(LOCTEXT("Suppressed", "Use the quieter sound while suppressed"))
		]
	];
	AddRow(LOCTEXT("SoundTrigger", "Sound trigger"), LOCTEXT("SoundTriggerTip", "Optional input name from 1 to 64 characters. Blank uses this hold's normal attack input."),
		SNew(SEditableTextBox)
		.HintText(LOCTEXT("SoundTriggerHint", "Leave blank for the usual attack"))
		.Text_Lambda([this] { return FText::FromString(Working->FireSoundTrigger); })
		.OnTextChanged_Lambda([this](const FText& Value) { Working->FireSoundTrigger = Value.ToString().Left(64); }));

	return SNew(SScrollBox) + SScrollBox::Slot()[Rows];
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeThumbnailStep()
{
	return SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			SNew(SMantleThumbnailSection)
				.Target(FMantleThumbnailTarget::Square())
				.AngleSliders(true)
				.DefaultAngle(FMantleModelThumbnail::DefaultView())
				.Choice_Lambda([this] { return ThumbnailChoice; })
				.OnChoiceChanged_Lambda([this](const FMantleThumbnailChoice& Choice)
				{
					ThumbnailChoice = Choice;
					SaveThumbnailChoice(MantleWeaponBuilderLogic::SafeAssetName(Working->DisplayName));
				})
				.Render(FMantleModelThumbnail::RenderFor([this]() -> UObject* { return LoadModel(); }))
		];
}

void SMantleWeaponBuilder::LoadThumbnailChoice(const FString& SafeName)
{
	FMantleThumbnailStore::Load(SafeName, TEXT("weapon"), ThumbnailChoice, FMantleThumbnailStore::DefaultConfigFile());
}

void SMantleWeaponBuilder::SaveThumbnailChoice(const FString& SafeName)
{
	FMantleThumbnailStore::Save(SafeName, TEXT("weapon"), ThumbnailChoice, FMantleThumbnailStore::DefaultConfigFile());
}

TSharedRef<SWidget> SMantleWeaponBuilder::MakeCreateStep()
{
	using namespace MantleWeaponBuilderPanelPrivate;
	return SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text_Lambda([this] { return SummaryText(); })
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.Text(LOCTEXT("TestLocally", "Test locally"))
					.IsEnabled_Lambda([this] { return CanTestLocally(); })
					.ToolTipText_Lambda([this]
					{
						return CanTestLocally()
							? LOCTEXT("TestLocallyTip", "Opens the game with this item in your hands.")
							: LOCTEXT("TestLocallyTipOff", "Press Create item first. If you change anything after that, press it again.");
					})
					.OnClicked_Lambda([this]
					{
						TestLocally();
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				.Padding(12.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text_Lambda([this]
					{
						return CanTestLocally()
							? LOCTEXT("TestLocallyHelp", "Opens the game with this item in your hands.")
							: LOCTEXT("TestLocallyHelpOff", "Press Create item first, and again after any change. Then you can try it here.");
					})
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Visibility_Lambda([this] { return TestResult.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				.ColorAndOpacity_Lambda([this] { return FSlateColor(bTestResultIsError ? WarnColor() : GoodColor()); })
				.Text_Lambda([this] { return TestResult; })
			]
			// #840 step 6: publish to the creator's library, from where a place stores it (Place Settings > Storage).
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 20.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("BoldFont"))
				.Text(LOCTEXT("PublishHeading", "Publish to your library"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
				.IsChecked_Lambda([this] { return PublishChoice.bPublic ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { if (State == ECheckBoxState::Checked) { PublishChoice.bPublic = true; } })
				[
					SNew(STextBlock).Text(LOCTEXT("PublishPublic", "Public: other creators can find it and use it in their places"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
				.IsChecked_Lambda([this] { return PublishChoice.bPublic ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { if (State == ECheckBoxState::Checked) { PublishChoice.bPublic = false; } })
				[
					SNew(STextBlock).Text(LOCTEXT("PublishPrivate", "Private: only you can use it"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.Visibility_Lambda([this] { return PublishChoice.bPublic ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsChecked_Lambda([this] { return PublishChoice.bRightsDeclared ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { PublishChoice.bRightsDeclared = State == ECheckBoxState::Checked; })
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text(LOCTEXT("PublishRights", "I own this content or its license permits public redistribution on Mantle"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 10.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(&FAppStyle::Get(), "PrimaryButton")
					.Text(LOCTEXT("Publish", "Publish"))
					.IsEnabled_Lambda([this] { return CanPublish(); })
					.ToolTipText(LOCTEXT("PublishTip", "Uploads this item and adds it to your Mantle library. Publishing again after a change adds a new version."))
					.OnClicked_Lambda([this]
					{
						Publish();
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				.Padding(12.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text_Lambda([this]
					{
						if (!CanTestLocally())
						{
							return LOCTEXT("PublishHelpOff", "Press Create item first, and again after any change. Then you can publish it.");
						}
						if (PublishChoice.bPublic && !PublishChoice.bRightsDeclared)
						{
							return LOCTEXT("PublishHelpRights", "Tick the declaration to publish publicly, or choose Private.");
						}
						return LOCTEXT("PublishHelp", "Adds this item to your library. A place then stores it in Place Settings > Storage.");
					})
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Visibility_Lambda([this]
				{
					bool bError = false;
					return PublishStatusText(bError).IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.ColorAndOpacity_Lambda([this]
				{
					bool bError = false;
					PublishStatusText(bError);
					return FSlateColor(bError ? WarnColor() : GoodColor());
				})
				.Text_Lambda([this]
				{
					bool bError = false;
					return PublishStatusText(bError);
				})
			]
		];
}

bool SMantleWeaponBuilder::CanPublish() const
{
	return CanTestLocally() && !CreatedSafeName.IsEmpty() && PublishChoice.IsReady() && !FMantleWeaponPublish::Get().IsBusy();
}

void SMantleWeaponBuilder::Publish()
{
	if (!CanPublish())
	{
		return;
	}
	FString Error;
	PublishRefusal = FMantleWeaponPublish::Get().Start(CreatedSafeName, PublishChoice, Error) ? FText::GetEmpty() : FText::FromString(Error);
}

FText SMantleWeaponBuilder::PublishStatusText(bool& bOutIsError) const
{
	bOutIsError = false;
	if (!PublishRefusal.IsEmpty())
	{
		bOutIsError = true;
		return PublishRefusal;
	}
	const FMantleWeaponPublish& Publisher = FMantleWeaponPublish::Get();
	const TSharedPtr<FMantlePlacePublishSession> Session = Publisher.GetSession();
	if (!Session.IsValid() || CreatedSafeName.IsEmpty() || !Publisher.GetWeaponName().Equals(CreatedSafeName, ESearchCase::IgnoreCase))
	{
		return FText::GetEmpty();
	}
	if (!Session->IsFinished())
	{
		return FText::FromString(FString::Printf(TEXT("%s (%d%%)"), *Session->GetStatusText(), FMath::RoundToInt(Session->GetProgress() * 100.f)));
	}
	bOutIsError = !Session->Succeeded();
	FString Said = Session->GetResult().Message;
	// The first thing to fix, when the publish names one (a material that could not be prepared, a refused file).
	if (bOutIsError)
	{
		for (const TArray<FMantleValidationIssue>* Issues : { &Session->GetResult().Validation.Issues, &Session->GetAttention() })
		{
			if (const FMantleValidationIssue* First = Issues->FindByPredicate([](const FMantleValidationIssue& Issue) { return Issue.Severity == EMantleIssueSeverity::Error; }))
			{
				Said += TEXT(" ") + First->Problem + (First->Remedy.IsEmpty() ? FString() : TEXT(" ") + First->Remedy);
				break;
			}
		}
	}
	return FText::FromString(Said);
}

bool SMantleWeaponBuilder::CanTestLocally() const
{
	return !bSelectedAssetEditedSinceCreate
		&& MantleWeaponBuilderLogic::CanTestLocally(CreatedSignature, MantleWeaponBuilderLogic::EditSignature(*Working));
}

bool SMantleWeaponBuilder::IsSelectedAssetPackage(const UObject* Object) const
{
	if (!Object || !Object->GetOutermost())
	{
		return false;
	}
	const FString PackageName = Object->GetOutermost()->GetName();
	auto Matches = [&PackageName](const FSoftObjectPath& Path)
	{
		return !Path.IsNull() && Path.GetLongPackageName().Equals(PackageName, ESearchCase::IgnoreCase);
	};
	if (Matches(Working->Model.ToSoftObjectPath()) || Matches(Working->Projectile.Model.ToSoftObjectPath())
		|| Matches(Working->FireSound.ToSoftObjectPath()) || Matches(Working->FireSuppressedSound.ToSoftObjectPath())
		|| Matches(Working->ClipHold.ToSoftObjectPath()) || Matches(Working->ClipUse.ToSoftObjectPath())
		|| Matches(Working->ClipEquip.ToSoftObjectPath()) || Matches(Working->ClipPutAway.ToSoftObjectPath())
		|| Matches(SourceAssetPath))
	{
		return true;
	}
	for (const TSoftObjectPtr<UObject>& Section : Working->MagazineSections)
	{
		if (Matches(Section.ToSoftObjectPath())) return true;
	}
	for (const FMantleWeaponSourcePart& Part : Working->Parts)
	{
		if (Matches(Part.Model.ToSoftObjectPath())) return true;
	}
	for (const FMantleWeaponSourceAttachment& Attachment : Working->Attachments)
	{
		if (Matches(Attachment.Model.ToSoftObjectPath())) return true;
	}
	return false;
}

void SMantleWeaponBuilder::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (!IsSelectedAssetPackage(Object))
	{
		return;
	}
	bSelectedAssetEditedSinceCreate = true;
	CreatedSignature.Reset();
	TestResult = LOCTEXT("SelectedAssetChanged", "A selected model, sound or animation changed. Create the item again before testing it.");
	bTestResultIsError = false;
}

void SMantleWeaponBuilder::TestLocally()
{
	if (!CanTestLocally())
	{
		return;
	}
	TestResult = LOCTEXT("TestStarting", "Getting your item ready to try...");
	bTestResultIsError = false;

	FString Error;
	FString Notice;
	const bool bOk = FMantleTestLocally::Get().RunWithWeapon(FMantleWeaponToTry::FromBuilderName(CreatedSafeName), Error, Notice);
	if (bOk)
	{
		FString Said = TEXT("The game is opening with your item in your hands.");
		if (!Notice.IsEmpty())
		{
			Said += TEXT(" ") + Notice;
		}
		TestResult = FText::FromString(Said);
		bTestResultIsError = false;
	}
	else
	{
		TestResult = FText::FromString(Error.IsEmpty() ? FString(TEXT("The test was canceled.")) : Error);
		bTestResultIsError = !Error.IsEmpty();
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Create.

void SMantleWeaponBuilder::Create()
{
	using namespace MantleWeaponBuilderLogic;
	CreatedSignature.Reset();
	bSelectedAssetEditedSinceCreate = false;
	TestResult = FText::GetEmpty();

	// A weapon this window has not made yet never lands on a weapon that is already saved: it takes the next free name.
	FText RenamedNote;
	const bool bUpdatingSameWeapon = !CreatedSafeName.IsEmpty() && SafeAssetName(Working->DisplayName).Equals(CreatedSafeName, ESearchCase::IgnoreCase);
	if (!bUpdatingSameWeapon)
	{
		TArray<FString> TakenSafeNames;
		TArray<FString> Folders;
		const FString WeaponsFolder = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("MantleWeapons"));
		IFileManager::Get().FindFiles(Folders, *(WeaponsFolder / TEXT("*")), false, true);
		for (const FString& Folder : Folders)
		{
			// An empty folder left by a failed try holds no weapon.
			TArray<FString> Files;
			IFileManager::Get().FindFilesRecursive(Files, *(WeaponsFolder / Folder), TEXT("*.*"), true, false);
			if (Files.Num() > 0)
			{
				TakenSafeNames.Add(Folder);
				// Pre-60-character outputs are kept intact, but reserve the canonical prefix too so
				// a new source cannot collide with an older long folder after safe-name trimming.
				const FString CanonicalFolder = SafeAssetName(Folder);
				if (!CanonicalFolder.Equals(Folder, ESearchCase::IgnoreCase))
				{
					TakenSafeNames.Add(CanonicalFolder);
				}
			}
		}
		const FString Wanted = Working->DisplayName.TrimStartAndEnd();
		const FString Free = FirstFreeDisplayName(Wanted, TakenSafeNames);
		if (Free != Wanted)
		{
			RenamedNote = FText::Format(LOCTEXT("NameTaken", "A weapon called {0} already exists, so this one is saved as {1}."), FText::FromString(Wanted), FText::FromString(Free));
			Working->DisplayName = Free;
		}
	}

	const FString PackagePath = SourcePackagePath(Working->DisplayName);
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackagePath);

	UPackage* Package = CreatePackage(*PackagePath);
	UMantleWeaponSource* Asset = Package ? FindObject<UMantleWeaponSource>(Package, *AssetName) : nullptr;
	const bool bNew = Asset == nullptr;
	if (Package && !Asset)
	{
		Asset = NewObject<UMantleWeaponSource>(Package, FName(*AssetName), RF_Public | RF_Standalone);
	}

	bool bSaved = false;
	if (Asset)
	{
		Working->DisplayName = Working->DisplayName.TrimStartAndEnd();
		Working->Tuning = ClampTuning(Working->Tuning);
		MantleWeaponBuilderPanelPrivate::CopySourceProperties(*Working, *Asset);
		Package->MarkPackageDirty();
		if (bNew)
		{
			FAssetRegistryModule::AssetCreated(Asset);
		}

		const FString Filename = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		bSaved = UPackage::SavePackage(Package, Asset, *Filename, SaveArgs);
	}

	if (!bSaved)
	{
		FNotificationInfo Info(LOCTEXT("SaveFailed", "The weapon could not be saved."));
		Info.SubText = LOCTEXT("SaveFailedSub", "Check that your project's files are not read-only, then try again.");
		Info.ExpireDuration = 10.f;
		FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(SNotificationItem::CS_Fail);
		return;
	}

	CreatedSafeName = SafeAssetName(Working->DisplayName);
	// #124: the picture's choice goes with the weapon Create wrote, under its final name, so publishing finds it.
	SaveThumbnailChoice(CreatedSafeName);
	SourceAssetPath = FSoftObjectPath(Asset);
	SourceBaselineSignature = EditSignature(*Asset);

	TArray<FText> Messages;
	if (!RenamedNote.IsEmpty())
	{
		Messages.Add(RenamedNote);
	}
	const bool bExported = FMantleWeaponBuilderExport::Export(*Asset, Messages);
	// Test locally is offered for exactly what was just written, and only if its files were.
	CreatedSignature = bExported ? EditSignature(*Asset) : FString();
	bSelectedAssetEditedSinceCreate = false;
	TestResult = FText::GetEmpty();
	FString Joined;
	for (const FText& Message : Messages)
	{
		Joined += (Joined.IsEmpty() ? TEXT("") : TEXT("\n")) + Message.ToString();
	}

	FNotificationInfo Info(bExported
		? FText::Format(LOCTEXT("Saved", "Saved {0}."), FText::FromString(Asset->DisplayName))
		: FText::Format(LOCTEXT("NotReady", "{0} isn't ready yet."), FText::FromString(Asset->DisplayName)));
	Info.SubText = FText::FromString(Joined);
	Info.ExpireDuration = 8.f;
	FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(bExported ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
}

#undef LOCTEXT_NAMESPACE
