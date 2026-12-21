// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UWidget;
class UWidgetBlueprint;
class UWidgetTree;

/** Widget tree of a Widget Blueprint as indented text, read and edited in the same form */
class FClaireonWidgetScript
{
public:
	/** InTree is the tree of the Blueprint or a copy of it that takes the errors of a script */
	FClaireonWidgetScript(UWidgetBlueprint* InBlueprint, UWidgetTree* InTree);

	/** The tree, changed properties only */
	FString Write() const;
	/** Runs the script, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** What the script did and the names of new widgets */
	FString Report() const;
	bool ChangedTree() const { return !NewWidgets.IsEmpty() || Moved > 0 || Removed > 0; }

private:
	/** A widget, or a named slot of it. The named slots of the parent class have no widget */
	struct FPlace
	{
		UWidget* Widget = nullptr;
		FName Slot;
	};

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
	TArray<UWidget*> NewWidgets;
	int32 ValuesSet = 0;
	int32 Moved = 0;
	int32 Removed = 0;
};
