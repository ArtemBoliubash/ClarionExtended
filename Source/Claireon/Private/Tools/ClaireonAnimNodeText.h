// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class UAnimGraphNode_Base;
class UEdGraphNode;
struct FAnimGraphNodePropertyBinding;

/** Settings of anim graph nodes that are not on a pin, as lines of a Blueprint script */
class FClaireonAnimNodeText
{
public:
	/** 'Name = value' for changed settings and 'Name <- bind(Path)' for bindings */
	static FString Write(const UEdGraphNode* Node);
	/** Whether the node has a setting with this name that none of its visible pins shows */
	static bool IsSetting(const UEdGraphNode* Node, const FString& Name);
	static bool Set(UEdGraphNode* Node, const FString& Name, const FString& Value, FString& OutError);
	/** Binds a property to a variable or function path like 'Movement.Speed', 'None' ends it */
	static bool Bind(UEdGraphNode* Node, const FString& Name, const FString& Path, FString& OutError);
	/** Makes the pin of a property, a variable of a linked graph or the next pose of a blend. Settings of the node itself only without bOnlyPoses */
	static void ShowPin(UEdGraphNode* Node, const FString& Name, bool bOnlyPoses);
	/** What a Property Access node reads, empty for other nodes */
	static FString AccessPath(const UEdGraphNode* Node);

private:
	static bool IsAccess(const UEdGraphNode* Node);
	/** 'BlendTime_2' becomes 'BlendTime', 'Layers[0].Name' becomes 'Layers' */
	static FName BaseName(const FString& Name);
	static FString ExtraWord(const UEdGraphNode* Node);
	static TMap<FName, FAnimGraphNodePropertyBinding>* Bindings(const UAnimGraphNode_Base* Node);
	static bool SetAccessPath(UEdGraphNode* Node, const FString& Path, FString& OutError);
	static bool SetFunction(UAnimGraphNode_Base* Node, FStructProperty* Property, const FString& Value, FString& OutError);
	static bool SetEnumEntries(UAnimGraphNode_Base* Node, const FString& Value, FString& OutError);
	static bool SetCache(UAnimGraphNode_Base* Node, const FString& Value, FString& OutError);
};
