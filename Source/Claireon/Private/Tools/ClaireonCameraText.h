// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class UBaseCameraObject;

/** What the property lines of Camera Assets, Camera Rigs and Camera Shakes do not have: 'param' lines, graph nodes and the build */
class FClaireonCameraText
{
public:
	/** Whether the asset has camera nodes or transitions inside */
	static bool IsCamera(const UObject* Asset);
	/** The exposed parameters as 'param Name = RootNode.Children[0].BoomLength' */
	static FString WriteParameters(const UObject* Asset);
	static bool IsParameterLine(const FString& Line);
	static bool RunParameterLine(UObject* Asset, const FString& Line, FString& OutError);
	/** Every camera node and transition in the asset with its path */
	static TMap<UObject*, FString> Collect(const UObject* Asset);
	/** Gives the graphs of the editor the new nodes and takes the deleted ones from them */
	static void UpdateGraphs(UObject* Asset, const TMap<UObject*, FString>& Before);
	/** Builds the asset as its editor does, returns the messages */
	static FString Build(UObject* Asset);

private:
	static void CollectInside(UObject* Object, const FString& Path, TMap<UObject*, FString>& Out);
	/** Graph of the asset that shows the object with this path */
	static FName GraphOf(const UObject* Asset, const FString& Path);
	static int32 HeightOf(const UObject* Object);
	/** Exposes a property or a custom parameter of the node */
	static bool Expose(UBaseCameraObject* Camera, class UCameraNode* Node, FName Property, const FString& Name, FString& OutError);
};
