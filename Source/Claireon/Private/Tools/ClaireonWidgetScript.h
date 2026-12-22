// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"
#include "Tools/ClaireonWidgetViewText.h"

class FDelegateProperty;
class UWidget;
class UWidgetAnimation;
class UWidgetBlueprint;
class UWidgetTree;

/** Widget tree, bindings, view models and animations of a Widget Blueprint as indented text, read and edited in the same form */
class FClaireonWidgetScript
{
public:
	/** InTree is the tree of the Blueprint or a copy of it that takes the errors of a script */
	FClaireonWidgetScript(UWidgetBlueprint* InBlueprint, UWidgetTree* InTree);

	/** The tree, changed properties only. A channel of an animation with more keys than MaxKeys is only counted, 0 shows all */
	FString Write(int32 MaxKeys = 0) const;
	/** Runs the script, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** What the script did and the names of new widgets */
	FString Report() const;
	bool ChangedTree() const { return bStructure || !NewWidgets.IsEmpty() || Moved > 0 || Removed > 0; }

private:
	/** A widget, or a named slot of it. The named slots of the parent class have no widget */
	struct FPlace
	{
		UWidget* Widget = nullptr;
		FName Slot;
		/** Name of a view model, its lines are settings */
		FString Model;
	};

	/** An animation and its lines, the sequence script runs them */
	struct FAnimationBlock
	{
		FClaireonTreeText::FNodeLine Head;
		bool bRemove = false;
		int32 Line = 0;
		FString Script;
	};

	/** Takes the animations out of the script, empty lines stay in their place */
	static bool SplitAnimations(const FString& Script, FString& OutTree, TArray<FAnimationBlock>& OutBlocks, FString& OutError);
	bool RunAnimation(const FAnimationBlock& Block, FString& OutError);
	/** 'Text <- GetTitle', 'Percent <- Stats.Health' or 'Text <- None' */
	bool RunBinding(const UWidget* Widget, const FString& Name, const FString& Source, FString& OutError);
	static FDelegateProperty* BindingTarget(const UWidget* Widget, const FString& Name);

	void WriteWidget(const UWidget* Widget, const FString& Indent, FString& Out) const;
	void WriteSlots(const UObject* Host, const FString& Indent, FString& Out) const;
	bool RunNode(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& OutPlace, FString& OutError);
	bool Attach(UWidget* Widget, const FPlace* Above, int32 Index, FString& OutError);
	void Detach(UWidget* Widget);
	bool Remove(const FString& Name, FString& OutError);
	/** The place that holds a widget now, false when nothing does */
	bool FindPlace(const UWidget* Widget, FPlace& OutPlace) const;
	UClass* FindWidgetClass(const FString& Name, FString& OutError) const;
	bool IsCopy() const;

	UWidgetBlueprint* Blueprint = nullptr;
	UWidgetTree* Tree = nullptr;
	FClaireonWidgetViewText View;
	TArray<UWidget*> NewWidgets;
	TArray<FString> AnimationReports;
	bool bStructure = false;
	int32 ValuesSet = 0;
	int32 Moved = 0;
	int32 Removed = 0;
};
