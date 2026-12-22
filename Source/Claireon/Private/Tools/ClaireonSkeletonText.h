// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class UBlendProfile;
class USkeletalMeshSocket;
class USkeleton;

/** Skeletons as 'socket', 'virtual bone', 'curve', 'notify', 'slot', 'profile' and 'retarget' lines */
class FClaireonSkeletonText
{
public:
	using FLines = TArray<TPair<int32, FString>>;

	/** Filter keeps only the lines that have this text and lists the bones that have it */
	static FString Write(const USkeleton* Skeleton, const FString& Filter);
	static bool Run(USkeleton* Skeleton, const FLines& Lines, FString& OutError);

private:
	/** Socket or profile that the lines below belong to */
	struct FBlock
	{
		USkeletalMeshSocket* Socket = nullptr;
		UBlendProfile* Profile = nullptr;
	};

	/** Names that end the same way go in one line. With bEach every name has its own, so a filter can find it */
	static FString WriteNames(const TCHAR* Kind, const TArray<TPair<FString, FString>>& Names, bool bEach);
	static bool RunLine(USkeleton* Skeleton, FBlock& Block, const FString& Line, FString& OutError);
	static bool RunSocket(USkeleton* Skeleton, FBlock& Block, FName Name, const FString& Bone, FString& OutError);
	static bool RunVirtualBone(USkeleton* Skeleton, FName Name, const FString& Bones, FString& OutError);
	static bool RunCurve(USkeleton* Skeleton, FName Name, const FString& Flags, FString& OutError);
	static bool RunSlot(USkeleton* Skeleton, FName Name, const FString& Group, FString& OutError);
	static bool RunProfile(USkeleton* Skeleton, FBlock& Block, FName Name, const FString& Mode, FString& OutError);
	static bool RunRetarget(USkeleton* Skeleton, const FString& Bone, const FString& Mode, FString& OutError);
	static bool Rename(USkeleton* Skeleton, const FString& Kind, FName Old, FName New, FString& OutError);
	static bool Delete(USkeleton* Skeleton, const FString& Kind, FName Name, FString& OutError);

	/** Cuts the kind of a line: 'virtual bone', 'socket' and so on. Empty when the line has none */
	static FString CutKind(FString& Line);
	/** Whether the skeleton has something of this kind with this name */
	static bool Has(const USkeleton* Skeleton, const FString& Kind, FName Name);
	static int32 FindBone(const USkeleton* Skeleton, const FString& Name, FString& OutError);
	/** One line for each bone whose value differs, or for a bone with all of its children */
	static FString WriteBones(const USkeleton* Skeleton, const TArray<FString>& Values, const FString& Default, const FString& Prefix);
};
