// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "ClaireonWidgetAnimationHandlers.h"

#include "Animation/WidgetAnimation.h"
#include "Animation/WidgetAnimationBinding.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "MovieScene.h"
#include "MovieSceneBinding.h"
#include "MovieScenePossessable.h"
#include "MovieSceneTrack.h"
#include "Tracks/MovieScenePropertyTrack.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"

#include "Tools/ClaireonSequenceHelpers.h"
#include "ClaireonWidgetHelpers.h"

// ============================================================================
// Widget-animation Apply handlers -- free functions used by the per-op
// ClaireonWidgetBPTool_* tools and by FClaireonSpecApplicator_WidgetBP. Single
// definition per TU.
// ============================================================================

namespace Claireon::WidgetAnimation
{

UWidgetAnimation* FindWidgetAnimationByName(UWidgetBlueprint* WBP, const FString& AnimationName)
{
	if (!IsValid(WBP) || AnimationName.IsEmpty())
	{
		return nullptr;
	}
	const FName Target(*AnimationName);
	for (UWidgetAnimation* Anim : WBP->Animations)
	{
		if (IsValid(Anim) && Anim->GetFName() == Target)
		{
			return Anim;
		}
	}
	return nullptr;
}

bool ApplyCreateAnimation(UWidgetBlueprint* WBP, const FString& AnimationName, float Duration,
	const FString& DisplayLabel, UWidgetAnimation*& OutAnim, FString& OutError)
{
	OutAnim = nullptr;
	OutError.Reset();
	if (!IsValid(WBP))
	{
		OutError = TEXT("widget blueprint is null");
		return false;
	}
	if (AnimationName.IsEmpty())
	{
		OutError = TEXT("animation_name is required");
		return false;
	}
	if (FindWidgetAnimationByName(WBP, AnimationName) != nullptr)
	{
		OutError = FString::Printf(TEXT("animation '%s' already exists on %s"), *AnimationName, *WBP->GetName());
		return false;
	}
	const float ClampedDuration = FMath::Max(Duration, 0.01f);

	// Engine pattern mirrors AnimationTabSummoner.cpp:258-268 commit path.
	UWidgetAnimation* NewAnim = NewObject<UWidgetAnimation>(WBP, UWidgetAnimation::StaticClass(), NAME_None, RF_Transactional);
	if (!IsValid(NewAnim))
	{
		OutError = TEXT("NewObject<UWidgetAnimation> returned null");
		return false;
	}
	const FString Label = DisplayLabel.IsEmpty() ? AnimationName : DisplayLabel;
	NewAnim->SetDisplayLabel(Label);
	NewAnim->Rename(*AnimationName, WBP, REN_DontCreateRedirectors);

	UMovieScene* MS = NewObject<UMovieScene>(NewAnim, FName(*AnimationName), RF_Transactional);
	NewAnim->MovieScene = MS;
	MS->SetDisplayRate(FFrameRate(20, 1));
	const FFrameRate TickResolution = MS->GetTickResolution();
	const FFrameNumber InFrame = FFrameNumber(0);
	const FFrameNumber OutFrame = (ClampedDuration * TickResolution).FloorToFrame();
	MS->SetPlaybackRange(TRange<FFrameNumber>(InFrame, OutFrame + FFrameNumber(1)));
#if WITH_EDITORONLY_DATA
	FMovieSceneEditorData& EditorData = MS->GetEditorData();
	EditorData.WorkStart = 0.0;
	EditorData.WorkEnd = ClampedDuration;
#endif

	WBP->Modify();
	WBP->Animations.Add(NewAnim);
	ClaireonWidgetHelpers::NotifyVariableAdded(WBP, NewAnim->GetFName());
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WBP);

	OutAnim = NewAnim;
	return true;
}

bool ApplyDeleteAnimation(UWidgetBlueprint* WBP, const FString& AnimationName, FString& OutError)
{
	OutError.Reset();
	if (!IsValid(WBP))
	{
		OutError = TEXT("widget blueprint is null");
		return false;
	}
	UWidgetAnimation* Anim = FindWidgetAnimationByName(WBP, AnimationName);
	if (!IsValid(Anim))
	{
		OutError = FString::Printf(TEXT("animation '%s' not found on %s"), *AnimationName, *WBP->GetName());
		return false;
	}
	WBP->Modify();
	const FName RemovedAnimName = Anim->GetFName();
	// Engine pattern from AnimationTabSummoner::OnDeleteAnimation: reparent to
	// transient package so the WBP no longer owns the asset. Avoids future name
	// collisions; GC sweep reclaims it.
	Anim->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
	WBP->Animations.Remove(Anim);
	ClaireonWidgetHelpers::NotifyVariableRemoved(WBP, RemovedAnimName);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WBP);
	return true;
}

bool ApplyRenameAnimation(UWidgetBlueprint* WBP, const FString& OldName, const FString& NewName, FString& OutError)
{
	OutError.Reset();
	if (!IsValid(WBP))
	{
		OutError = TEXT("widget blueprint is null");
		return false;
	}
	if (NewName.IsEmpty())
	{
		OutError = TEXT("new_name is required");
		return false;
	}
	UWidgetAnimation* Anim = FindWidgetAnimationByName(WBP, OldName);
	if (!IsValid(Anim))
	{
		OutError = FString::Printf(TEXT("animation '%s' not found on %s"), *OldName, *WBP->GetName());
		return false;
	}
	if (FindWidgetAnimationByName(WBP, NewName) != nullptr)
	{
		OutError = FString::Printf(TEXT("animation '%s' already exists on %s"), *NewName, *WBP->GetName());
		return false;
	}
	const FName OldFName = Anim->GetFName();
	const FName NewFName(*NewName);

	WBP->Modify();
	Anim->Modify();

	// Update the GUID bookkeeping before the object renames: Rename() broadcasts
	// and can trigger an immediate recompile, whose validation expects the map to
	// already know the new name.
	ClaireonWidgetHelpers::NotifyVariableRenamed(WBP, OldFName, NewFName);

	if (UMovieScene* MS = Anim->GetMovieScene(); IsValid(MS))
	{
		MS->Modify();
		MS->Rename(*NewName, nullptr, REN_DontCreateRedirectors);
	}
	Anim->SetDisplayLabel(NewName);
	Anim->Rename(*NewName, nullptr, REN_DontCreateRedirectors);

	// Widget animations are exposed as BP variables -- fix up references.
	FBlueprintEditorUtils::ReplaceVariableReferences(WBP, OldFName, NewFName);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WBP);
	return true;
}

}  // namespace Claireon::WidgetAnimation
