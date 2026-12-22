// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonSkeletonText.h"
#include "Tools/ClaireonPropertyText.h"
#include "Animation/AnimCurveMetadata.h"
#include "Animation/BlendProfile.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMeshSocket.h"

FString FClaireonSkeletonText::WriteBones(const USkeleton* Skeleton, const TArray<FString>& Values, const FString& Default, const FString& Prefix)
{
	const FReferenceSkeleton& Bones = Skeleton->GetReferenceSkeleton();
	// What the lines so far give to each bone
	TArray<FString> Given;
	Given.Init(Default, Values.Num());
	FString Out;
	for (int32 Bone = 0; Bone < Values.Num(); ++Bone)
	{
		if (Values[Bone] == Given[Bone])
		{
			continue;
		}
		TArray<int32> Children;
		bool bSame = true;
		for (int32 Child = Bone + 1; Child < Values.Num(); ++Child)
		{
			if (Bones.BoneIsChildOf(Child, Bone))
			{
				Children.Add(Child);
				bSame &= Values[Child] == Values[Bone];
			}
		}
		const bool bChildren = bSame && !Children.IsEmpty();
		Out += FString::Printf(TEXT("%s%s = %s%s\n"), *Prefix, *Bones.GetBoneName(Bone).ToString(), *Values[Bone], bChildren ? TEXT(" children") : TEXT(""));
		Given[Bone] = Values[Bone];
		for (const int32 Child : bChildren ? Children : TArray<int32>())
		{
			Given[Child] = Values[Bone];
		}
	}
	return Out;
}

FString FClaireonSkeletonText::WriteNames(const TCHAR* Kind, const TArray<TPair<FString, FString>>& Names, const bool bEach)
{
	FString Out;
	int32 InLine = 0;
	for (int32 Index = 0; Index < Names.Num(); ++Index)
	{
		const bool bEnd = bEach || Index + 1 == Names.Num() || Names[Index + 1].Value != Names[Index].Value || InLine == 9;
		Out += (InLine == 0 ? FString(Kind) + TEXT(" ") : FString(TEXT(", "))) + Names[Index].Key + (bEnd ? Names[Index].Value + TEXT("\n") : FString());
		InLine = bEnd ? 0 : InLine + 1;
	}
	return Out;
}

FString FClaireonSkeletonText::Write(const USkeleton* Skeleton, const FString& Filter)
{
	const FReferenceSkeleton& Bones = Skeleton->GetReferenceSkeleton();
	FString Out = FClaireonPropertyText::Write(Skeleton, FString(), {TEXT("BoneTree"), TEXT("AssetUserData")});

	const UEnum* Modes = StaticEnum<EBoneTranslationRetargetingMode::Type>();
	TArray<FString> Values;
	for (int32 Bone = 0; Bone < Bones.GetRawBoneNum(); ++Bone)
	{
		Values.Add(Modes->GetNameStringByValue(Skeleton->GetBoneTranslationRetargetingMode(Bone)));
	}
	Out += WriteBones(Skeleton, Values, Modes->GetNameStringByValue(EBoneTranslationRetargetingMode::Animation), TEXT("retarget "));

	for (const FVirtualBone& Bone : Skeleton->GetVirtualBones())
	{
		Out += FString::Printf(TEXT("virtual bone %s = %s -> %s\n"), *Bone.VirtualBoneName.ToString(), *Bone.SourceBoneName.ToString(), *Bone.TargetBoneName.ToString());
	}
	TArray<TPair<FString, FString>> Names;
	for (const FAnimSlotGroup& Group : Skeleton->GetSlotGroups())
	{
		if (Group.SlotNames.IsEmpty())
		{
			Out += FString::Printf(TEXT("slot group %s\n"), *Group.GroupName.ToString());
		}
		for (const FName& Slot : Group.SlotNames)
		{
			// Every skeleton has the default one
			if (Slot != FAnimSlotGroup::DefaultSlotName || Group.GroupName != FAnimSlotGroup::DefaultGroupName)
			{
				Names.Emplace(Slot.ToString(), TEXT(" = ") + Group.GroupName.ToString());
			}
		}
	}
	Out += WriteNames(TEXT("slot"), Names, !Filter.IsEmpty());
	Names.Reset();
	for (const FName& Notify : Skeleton->AnimationNotifies)
	{
		Names.Emplace(Notify.ToString(), FString());
	}
	Out += WriteNames(TEXT("notify"), Names, !Filter.IsEmpty());
	Names.Reset();
	Skeleton->ForEachCurveMetaData([&Names](const FName Name, const FCurveMetaData& Curve)
	{
		TArray<FString> Flags;
		if (Curve.Type.bMaterial)
		{
			Flags.Add(TEXT("material"));
		}
		if (Curve.Type.bMorphtarget)
		{
			Flags.Add(TEXT("morph"));
		}
		if (Curve.MaxLOD != 255)
		{
			Flags.Add(FString::Printf(TEXT("lod %d"), Curve.MaxLOD));
		}
		for (const FBoneReference& Bone : Curve.LinkedBones)
		{
			Flags.Add(TEXT("bone ") + Bone.BoneName.ToString());
		}
		Names.Emplace(Name.ToString(), (Flags.IsEmpty() ? TEXT("") : TEXT(" = ")) + FString::Join(Flags, TEXT(", ")));
	});
	// They have no order of their own, those with the same flags go together
	Names.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Value == B.Value ? A.Key < B.Key : A.Value < B.Value; });
	// A face has thousands of them
	Out += Filter.IsEmpty() && Names.Num() > 200 ? FString::Printf(TEXT("# %d curves, filter 'curve' lists them\n"), Names.Num()) : WriteNames(TEXT("curve"), Names, !Filter.IsEmpty());
	for (const USkeletalMeshSocket* Socket : Skeleton->Sockets)
	{
		if (Socket)
		{
			Out += FString::Printf(TEXT("socket %s = %s\n"), *Socket->SocketName.ToString(), *Socket->BoneName.ToString());
			Out += FClaireonPropertyText::Write(Socket, TEXT("    "));
		}
	}
	for (UBlendProfile* Profile : Skeleton->BlendProfiles)
	{
		if (!Profile)
		{
			continue;
		}
		// An undo loses the bone indices, the names stay
		Profile->RefreshBoneEntriesFromName();
		Values.Reset();
		for (int32 Bone = 0; Bone < Bones.GetNum(); ++Bone)
		{
			Values.Add(FString::SanitizeFloat(Profile->GetBoneBlendScale(Bone), 0));
		}
		Out += FString::Printf(TEXT("profile %s = %s\n"), *Profile->GetName(), *StaticEnum<EBlendProfileMode>()->GetNameStringByValue(static_cast<int64>(Profile->Mode)));
		Out += WriteBones(Skeleton, Values, FString::SanitizeFloat(Profile->GetDefaultBlendScale(), 0), TEXT("    "));
	}

	if (!Filter.IsEmpty())
	{
		// A line of a block keeps the line the block starts with
		TArray<FString> Lines;
		Out.ParseIntoArrayLines(Lines);
		Out.Reset();
		FString Head;
		bool bBlock = false;
		for (const FString& Line : Lines)
		{
			const bool bInside = Line.StartsWith(TEXT(" "));
			const bool bFound = Line.Contains(Filter);
			Head = bInside ? Head : Line + TEXT("\n");
			bBlock = bInside ? bBlock : bFound;
			if (bInside && bFound && !bBlock)
			{
				Out += Head;
				Head.Reset();
			}
			Out += bFound || bBlock ? Line + TEXT("\n") : FString();
		}
	}
	int32 Listed = 0;
	for (int32 Bone = 0; Bone < Bones.GetRawBoneNum() && !Filter.IsEmpty(); ++Bone)
	{
		const int32 Parent = Bones.GetParentIndex(Bone);
		const FString Line = FString::Printf(TEXT("# bone %s"), *Bones.GetBoneName(Bone).ToString());
		if (Line.Contains(Filter))
		{
			Out += Line + (Parent == INDEX_NONE ? TEXT("\n") : *FString::Printf(TEXT(" < %s\n"), *Bones.GetBoneName(Parent).ToString()));
			++Listed;
		}
	}
	return Listed > 0 ? Out : Out + FString::Printf(TEXT("# %d bones, filter 'bone' lists them\n"), Bones.GetRawBoneNum());
}

FString FClaireonSkeletonText::CutKind(FString& Line)
{
	for (const TCHAR* Kind : {TEXT("virtual bone"), TEXT("slot group"), TEXT("socket"), TEXT("notify"), TEXT("curve"), TEXT("slot"), TEXT("profile"), TEXT("retarget")})
	{
		if (Line.RemoveFromStart(FString(Kind) + TEXT(" ")))
		{
			Line.TrimStartAndEndInline();
			return Kind;
		}
	}
	return FString();
}

int32 FClaireonSkeletonText::FindBone(const USkeleton* Skeleton, const FString& Name, FString& OutError)
{
	const int32 Bone = Skeleton->GetReferenceSkeleton().FindBoneIndex(FName(*Name));
	if (Bone == INDEX_NONE)
	{
		OutError = FString::Printf(TEXT("bone '%s' not found, uobject_get_text with filter 'bone' lists them"), *Name);
	}
	return Bone;
}

bool FClaireonSkeletonText::Has(const USkeleton* Skeleton, const FString& Kind, const FName Name)
{
	if (Kind == TEXT("virtual bone"))
	{
		return Skeleton->GetVirtualBones().ContainsByPredicate([Name](const FVirtualBone& Bone) { return Bone.VirtualBoneName == Name; });
	}
	if (Kind == TEXT("slot"))
	{
		return Skeleton->ContainsSlotName(Name);
	}
	if (Kind == TEXT("slot group"))
	{
		return Skeleton->FindAnimSlotGroup(Name) != nullptr;
	}
	if (Kind == TEXT("socket"))
	{
		return Skeleton->FindSocket(Name) != nullptr;
	}
	if (Kind == TEXT("notify"))
	{
		return Skeleton->AnimationNotifies.Contains(Name);
	}
	if (Kind == TEXT("curve"))
	{
		return Skeleton->GetCurveMetaData(Name) != nullptr;
	}
	return Kind == TEXT("profile") && const_cast<USkeleton*>(Skeleton)->GetBlendProfile(Name) != nullptr;
}

bool FClaireonSkeletonText::RunSocket(USkeleton* Skeleton, FBlock& Block, const FName Name, const FString& Bone, FString& OutError)
{
	USkeletalMeshSocket* Socket = Skeleton->FindSocket(Name);
	if (Bone.IsEmpty() && !Socket)
	{
		OutError = FString::Printf(TEXT("a new socket needs its bone, like 'socket %s = hand_r'"), *Name.ToString());
		return false;
	}
	if (!Bone.IsEmpty() && FindBone(Skeleton, Bone, OutError) == INDEX_NONE)
	{
		return false;
	}
	if (!Socket)
	{
		Socket = NewObject<USkeletalMeshSocket>(Skeleton, NAME_None, RF_Transactional);
		Socket->SocketName = Name;
		Skeleton->Sockets.Add(Socket);
	}
	Socket->Modify();
	Socket->BoneName = Bone.IsEmpty() ? Socket->BoneName : FName(*Bone);
	Block.Socket = Socket;
	return true;
}

bool FClaireonSkeletonText::RunVirtualBone(USkeleton* Skeleton, FName Name, const FString& Bones, FString& OutError)
{
	FString Source;
	FString Target;
	if (!Bones.Split(TEXT("->"), &Source, &Target))
	{
		OutError = FString::Printf(TEXT("'%s' is not 'source bone -> target bone'"), *Bones);
		return false;
	}
	Source.TrimStartAndEndInline();
	Target.TrimStartAndEndInline();
	if (FindBone(Skeleton, Source, OutError) == INDEX_NONE || FindBone(Skeleton, Target, OutError) == INDEX_NONE)
	{
		return false;
	}
	if (!VirtualBoneNameHelpers::CheckVirtualBonePrefix(Name.ToString()))
	{
		Name = FName(*VirtualBoneNameHelpers::AddVirtualBonePrefix(Name.ToString()));
	}
	for (const FVirtualBone& Bone : Skeleton->GetVirtualBones())
	{
		const bool bBones = Bone.SourceBoneName == FName(*Source) && Bone.TargetBoneName == FName(*Target);
		if (bBones && Bone.VirtualBoneName == Name)
		{
			return true;
		}
		if (bBones || Bone.VirtualBoneName == Name)
		{
			OutError = FString::Printf(TEXT("there is already 'virtual bone %s = %s -> %s', rename or delete it first"), *Bone.VirtualBoneName.ToString(), *Bone.SourceBoneName.ToString(), *Bone.TargetBoneName.ToString());
			return false;
		}
	}
	return Skeleton->AddNewNamedVirtualBone(FName(*Source), FName(*Target), Name);
}

bool FClaireonSkeletonText::RunCurve(USkeleton* Skeleton, const FName Name, const FString& Flags, FString& OutError)
{
	FCurveMetaData Curve;
	TArray<FString> Parts;
	Flags.ParseIntoArray(Parts, TEXT(","));
	for (FString& Part : Parts)
	{
		Part.TrimStartAndEndInline();
		if (Part == TEXT("material"))
		{
			Curve.Type.bMaterial = true;
		}
		else if (Part == TEXT("morph"))
		{
			Curve.Type.bMorphtarget = true;
		}
		else if (Part.RemoveFromStart(TEXT("lod ")) && Part.IsNumeric() && FMath::IsWithinInclusive(FCString::Atoi(*Part), 0, 255))
		{
			Curve.MaxLOD = static_cast<uint8>(FCString::Atoi(*Part));
		}
		else if (Part.RemoveFromStart(TEXT("bone ")))
		{
			if (FindBone(Skeleton, Part, OutError) == INDEX_NONE)
			{
				return false;
			}
			Curve.LinkedBones.Emplace(FName(*Part));
			Curve.LinkedBones.Last().Initialize(Skeleton);
		}
		else
		{
			OutError = FString::Printf(TEXT("'%s' is not 'material', 'morph', 'lod 0..255' or 'bone Name'"), *Part);
			return false;
		}
	}
	Skeleton->AddCurveMetaData(Name, false);
	Skeleton->GetAssetUserData<UAnimCurveMetaData>()->Modify();
	*Skeleton->GetCurveMetaData(Name) = Curve;
	return true;
}

bool FClaireonSkeletonText::RunSlot(USkeleton* Skeleton, const FName Name, const FString& Group, FString& OutError)
{
	if (Group.IsEmpty())
	{
		OutError = FString::Printf(TEXT("a slot needs its group, like 'slot %s = DefaultGroup'"), *Name.ToString());
		return false;
	}
	Skeleton->SetSlotGroupName(Name, FName(*Group));
	return true;
}

bool FClaireonSkeletonText::RunProfile(USkeleton* Skeleton, FBlock& Block, const FName Name, const FString& Mode, FString& OutError)
{
	UBlendProfile* Profile = Skeleton->GetBlendProfile(Name);
	const int64 Value = StaticEnum<EBlendProfileMode>()->GetValueByNameString(Mode);
	if ((Mode.IsEmpty() && !Profile) || (!Mode.IsEmpty() && Value == INDEX_NONE))
	{
		OutError = FString::Printf(TEXT("a profile needs its mode, like 'profile %s = WeightFactor', TimeFactor or BlendMask"), *Name.ToString());
		return false;
	}
	const EBlendProfileMode NewMode = Mode.IsEmpty() ? Profile->Mode : static_cast<EBlendProfileMode>(Value);
	if (Profile && (Profile->Mode == EBlendProfileMode::BlendMask) != (NewMode == EBlendProfileMode::BlendMask))
	{
		OutError = FString::Printf(TEXT("profile '%s' is a %s, its bones mean something else in a %s, delete it first"), *Name.ToString(), *StaticEnum<EBlendProfileMode>()->GetNameStringByValue(static_cast<int64>(Profile->Mode)), *Mode);
		return false;
	}
	if (!Profile && StaticFindObjectFast(nullptr, Skeleton, Name))
	{
		OutError = FString::Printf(TEXT("the skeleton has another object with the name '%s'"), *Name.ToString());
		return false;
	}
	Profile = Profile ? Profile : Skeleton->CreateNewBlendProfile(Name);
	Profile->Modify();
	Profile->Mode = NewMode;
	Block.Profile = Profile;
	return true;
}

bool FClaireonSkeletonText::RunRetarget(USkeleton* Skeleton, const FString& Bone, const FString& Mode, FString& OutError)
{
	FString Name = Mode;
	const bool bChildren = Name.RemoveFromEnd(TEXT(" children"));
	const UEnum* Modes = StaticEnum<EBoneTranslationRetargetingMode::Type>();
	const int64 Value = Modes->GetValueByNameString(Name.TrimStartAndEnd());
	const int32 Index = FindBone(Skeleton, Bone, OutError);
	if (Index == INDEX_NONE)
	{
		return false;
	}
	if (Value == INDEX_NONE || Index >= Skeleton->GetReferenceSkeleton().GetRawBoneNum())
	{
		OutError = FString::Printf(TEXT("'%s' is not Animation, Skeleton, AnimationScaled, AnimationRelative or OrientAndScale of a real bone, ' children' after it takes the bones below too"), *Mode);
		return false;
	}
	Skeleton->SetBoneTranslationRetargetingMode(Index, static_cast<EBoneTranslationRetargetingMode::Type>(Value), bChildren);
	return true;
}

bool FClaireonSkeletonText::Rename(USkeleton* Skeleton, const FString& Kind, const FName Old, const FName New, FString& OutError)
{
	if (Kind.IsEmpty() || !Has(Skeleton, Kind, Old) || New.IsNone() || Has(Skeleton, Kind, New))
	{
		OutError = FString::Printf(TEXT("cannot rename %s '%s' to '%s', %s"), *Kind, *Old.ToString(), *New.ToString(), Kind.IsEmpty() ? TEXT("say what it is: 'rename socket A = B'") : Has(Skeleton, Kind, Old) ? TEXT("the new name is empty or taken") : TEXT("it is not there"));
		return false;
	}
	if (Kind == TEXT("virtual bone"))
	{
		if (!VirtualBoneNameHelpers::CheckVirtualBonePrefix(New.ToString()))
		{
			OutError = FString::Printf(TEXT("the name of a virtual bone starts with '%s'"), *VirtualBoneNameHelpers::VirtualBonePrefix);
			return false;
		}
		Skeleton->RenameVirtualBone(Old, New);
	}
	else if (Kind == TEXT("socket"))
	{
		USkeletalMeshSocket* Socket = Skeleton->FindSocket(Old);
		Socket->Modify();
		Socket->SocketName = New;
	}
	else if (Kind == TEXT("notify"))
	{
		Skeleton->RenameAnimationNotify(Old, New);
	}
	else if (Kind == TEXT("curve"))
	{
		Skeleton->RenameCurveMetaData(Old, New);
	}
	else if (Kind == TEXT("slot"))
	{
		Skeleton->RenameSlotName(Old, New);
	}
	else if (Kind == TEXT("profile"))
	{
		return Skeleton->RenameBlendProfile(Old, New) != nullptr;
	}
	else
	{
		OutError = TEXT("a slot group cannot be renamed, give its slots another one");
		return false;
	}
	return true;
}

bool FClaireonSkeletonText::Delete(USkeleton* Skeleton, const FString& Kind, const FName Name, FString& OutError)
{
	if (!Has(Skeleton, Kind, Name))
	{
		OutError = FString::Printf(TEXT("there is no %s '%s'"), Kind.IsEmpty() ? TEXT("socket, virtual bone, curve, notify, slot or profile") : *Kind, *Name.ToString());
		return false;
	}
	if (Kind == TEXT("virtual bone"))
	{
		Skeleton->RemoveVirtualBones({Name});
	}
	else if (Kind == TEXT("socket"))
	{
		Skeleton->Sockets.Remove(Skeleton->FindSocket(Name));
	}
	else if (Kind == TEXT("notify"))
	{
		Skeleton->RemoveAnimationNotify(Name);
	}
	else if (Kind == TEXT("curve"))
	{
		Skeleton->RemoveCurveMetaData(Name);
	}
	else if (Kind == TEXT("slot"))
	{
		Skeleton->RemoveSlotName(Name);
	}
	else if (Kind == TEXT("slot group"))
	{
		Skeleton->RemoveSlotGroup(Name);
	}
	else
	{
		// The name is free again for a new one
		UBlendProfile* Profile = Skeleton->GetBlendProfile(Name);
		Profile->Modify();
		Skeleton->BlendProfiles.Remove(Profile);
		Profile->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
	}
	return true;
}

bool FClaireonSkeletonText::RunLine(USkeleton* Skeleton, FBlock& Block, const FString& Line, FString& OutError)
{
	FString Rest = Line;
	const bool bRename = Rest.RemoveFromStart(TEXT("rename "));
	const bool bDelete = !bRename && Rest.RemoveFromStart(TEXT("del "));
	const FString Before = Rest;
	const FString Kind = CutKind(Rest);
	FString Name = Rest;
	FString Value;
	Rest.Split(TEXT("="), &Name, &Value);
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	if (Name.IsEmpty())
	{
		OutError = FString::Printf(TEXT("'%s' has no name"), *Line);
		return false;
	}
	if (!bRename && Name.Contains(TEXT(",")) && (Kind == TEXT("curve") || Kind == TEXT("notify") || Kind == TEXT("slot")))
	{
		TArray<FString> Names;
		Name.ParseIntoArray(Names, TEXT(","));
		for (const FString& One : Names)
		{
			if (!RunLine(Skeleton, Block, FString::Printf(TEXT("%s%s %s%s%s"), bDelete ? TEXT("del ") : TEXT(""), *Kind, *One.TrimStartAndEnd(), Value.IsEmpty() ? TEXT("") : TEXT(" = "), *Value), OutError))
			{
				return false;
			}
		}
		return true;
	}
	if (bRename)
	{
		return Rename(Skeleton, Kind, FName(*Name), FName(*Value), OutError);
	}
	if (bDelete && !Before.EndsWith(TEXT("]")))
	{
		Block = FBlock();
		return Delete(Skeleton, Kind, FName(*Name), OutError);
	}
	if (!Kind.IsEmpty())
	{
		Block = FBlock();
		if (Kind == TEXT("socket"))
		{
			return RunSocket(Skeleton, Block, FName(*Name), Value, OutError);
		}
		if (Kind == TEXT("virtual bone"))
		{
			return RunVirtualBone(Skeleton, FName(*Name), Value, OutError);
		}
		if (Kind == TEXT("curve"))
		{
			return RunCurve(Skeleton, FName(*Name), Value, OutError);
		}
		if (Kind == TEXT("slot"))
		{
			return RunSlot(Skeleton, FName(*Name), Value, OutError);
		}
		if (Kind == TEXT("profile"))
		{
			return RunProfile(Skeleton, Block, FName(*Name), Value, OutError);
		}
		if (Kind == TEXT("retarget"))
		{
			return RunRetarget(Skeleton, Name, Value, OutError);
		}
		if (Kind == TEXT("notify"))
		{
			Skeleton->AddNewAnimationNotify(FName(*Name));
			return true;
		}
		Skeleton->AddSlotGroupName(FName(*Name));
		return true;
	}
	if (Block.Profile)
	{
		const bool bChildren = Value.RemoveFromEnd(TEXT(" children"));
		Value.TrimEndInline();
		if (!Value.IsNumeric())
		{
			OutError = FString::Printf(TEXT("'%s' is not 'bone = 0.5' of profile '%s', ' children' after the number takes the bones below too"), *Line, *Block.Profile->GetName());
			return false;
		}
		const int32 Bone = FindBone(Skeleton, Name, OutError);
		if (Bone != INDEX_NONE)
		{
			Block.Profile->SetBoneBlendScale(Bone, FCString::Atof(*Value), bChildren, true);
		}
		return Bone != INDEX_NONE;
	}
	UObject* Object = Block.Socket ? static_cast<UObject*>(Block.Socket) : Skeleton;
	return FClaireonPropertyText::Apply(Object, Line, OutError);
}

bool FClaireonSkeletonText::Run(USkeleton* Skeleton, const FLines& Lines, FString& OutError)
{
	for (UBlendProfile* Profile : Skeleton->BlendProfiles)
	{
		if (Profile)
		{
			Profile->RefreshBoneEntriesFromName();
		}
	}
	FBlock Block;
	for (const TPair<int32, FString>& Line : Lines)
	{
		if (!RunLine(Skeleton, Block, Line.Value, OutError))
		{
			OutError = FString::Printf(TEXT("script line %d: %s: %s"), Line.Key, *Skeleton->GetName(), *OutError);
			return false;
		}
	}
	// Meshes and open editors take the sockets again
	Skeleton->PostEditChange();
	return true;
}
