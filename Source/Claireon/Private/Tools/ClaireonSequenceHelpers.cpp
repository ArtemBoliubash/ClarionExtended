// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonSequenceHelpers.h"

#include "ClaireonPathResolver.h"
#include "LevelSequence.h"
#include "LevelSequenceDirector.h"
#include "MovieScene.h"
#include "MovieSceneBinding.h"
#include "MovieScenePossessable.h"
#include "MovieSceneSpawnable.h"
#include "MovieSceneTrack.h"
#include "MovieSceneSection.h"
#include "MovieSceneMarkedFrame.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneChannel.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneVisibilityTrack.h"
#include "Tracks/MovieSceneEventTrack.h"
#include "Tracks/MovieSceneAudioTrack.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tracks/MovieSceneColorTrack.h"
#include "Animation/MovieSceneMarginTrack.h"
#include "Animation/MovieScene2DTransformTrack.h"
#include "Animation/MovieSceneWidgetMaterialTrack.h"
#include "Sections/MovieSceneEventSectionBase.h"
#include "Channels/MovieSceneEvent.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/DefaultValueHelper.h"

// Director Blueprint authoring
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/BlueprintEditorUtils.h"

// ---------------------------------------------------------------------------
// Asset loading
// ---------------------------------------------------------------------------

ULevelSequence* FClaireonSequenceHelpers::LoadLevelSequenceAsset(const FString& Path, FString& OutError)
{
	OutError.Reset();

	if (Path.IsEmpty())
	{
		OutError = TEXT("asset_path is empty");
		return nullptr;
	}

	ClaireonPathResolver::FResolveResult ResolveResult = ClaireonPathResolver::Resolve(Path);
	if (!ResolveResult.bSuccess)
	{
		OutError = ResolveResult.Error;
		return nullptr;
	}

	const FString ResolvedPath = ResolveResult.ResolvedPath.Path;
	FSoftObjectPath SoftPath(ResolvedPath);
	UObject* LoadedObj = SoftPath.TryLoad();
	if (!IsValid(LoadedObj))
	{
		OutError = FString::Printf(TEXT("Failed to load asset at path: %s"), *ResolvedPath);
		return nullptr;
	}

	ULevelSequence* Sequence = Cast<ULevelSequence>(LoadedObj);
	if (!IsValid(Sequence))
	{
		OutError = FString::Printf(TEXT("Asset at %s is not a Level Sequence (actual type: %s)"),
			*ResolvedPath, *LoadedObj->GetClass()->GetName());
		return nullptr;
	}

	return Sequence;
}

// ---------------------------------------------------------------------------
// Track class resolution
// ---------------------------------------------------------------------------

UClass* FClaireonSequenceHelpers::ResolveTrackClass(const FString& TypeName)
{
	if (TypeName.Equals(TEXT("transform"), ESearchCase::IgnoreCase))
	{
		return UMovieScene3DTransformTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("visibility"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneVisibilityTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("event"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneEventTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("audio"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneAudioTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("camera_cut"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneCameraCutTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("float"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneFloatTrack::StaticClass();
	}
	// Widget-common track types. camera_cut is intentionally not gated here --
	// UMovieScene::AddTrack routes through the owning sequence's ETrackSupport
	// callback, which rejects camera_cut on UWidgetAnimation.
	if (TypeName.Equals(TEXT("color"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneColorTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("margin"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneMarginTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("2d_transform"), ESearchCase::IgnoreCase))
	{
		return UMovieScene2DTransformTrack::StaticClass();
	}
	if (TypeName.Equals(TEXT("widget_material"), ESearchCase::IgnoreCase))
	{
		return UMovieSceneWidgetMaterialTrack::StaticClass();
	}
	return nullptr;
}

// ---------------------------------------------------------------------------
// Director Blueprint event endpoint authoring
// ---------------------------------------------------------------------------

UBlueprint* FClaireonSequenceHelpers::LoadBlueprintOrDirector(const FString& Path)
{
	UObject* Asset = LoadObject<UObject>(nullptr, *Path);
	const ULevelSequence* Sequence = Cast<ULevelSequence>(Asset);
	return Sequence ? Sequence->GetDirectorBlueprint() : Cast<UBlueprint>(Asset);
}

