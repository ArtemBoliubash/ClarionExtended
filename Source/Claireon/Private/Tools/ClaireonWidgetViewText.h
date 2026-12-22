// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "MVVMBlueprintViewModelContext.h"

class UMVVMBlueprintView;
class UWidget;
class UWidgetBlueprint;
struct FMVVMBlueprintPin;
struct FMVVMBlueprintPropertyPath;
struct FMVVMBlueprintViewBinding;

/** View models and view bindings (MVVM) of a Widget Blueprint as lines of the widget script */
class FClaireonWidgetViewText
{
public:
	/** With bInCheck nothing is written to the Blueprint, only errors are found */
	FClaireonWidgetViewText(UWidgetBlueprint* InBlueprint, bool bInCheck);

	/** 'Class #Name' of every view model with its changed settings */
	FString WriteModels() const;
	/** 'Property <- Model.Path' of one widget */
	FString WriteBindings(const UWidget* Widget, const FString& Indent) const;

	bool HasModel(const FString& Name) const { return Models.Contains(FName(*Name)); }
	static UClass* FindModelClass(const FString& Name);
	bool AddModel(const UClass* Class, const FString& Name, FString& OutError);
	bool SetModel(const FString& Name, const FString& Line, FString& OutError);
	void RemoveModel(const FString& Name);

	/** Whether the right side of a '<-' line reads a view model, '#Widget.Path' or a conversion 'Function(Pin=Path)' */
	bool IsSource(const FString& Source) const;
	bool Bind(const UWidget* Widget, const FString& Property, const FString& Source, const TFunctionRef<UWidget*(const FString&)>& FindWidget, FString& OutError);
	/** True when there was a view binding of the property. An empty name stands for all properties */
	bool Unbind(const UWidget* Widget, const FString& Property);

private:
	FString WritePath(const FMVVMBlueprintPropertyPath& Path) const;
	FString WriteSource(const FMVVMBlueprintViewBinding& Binding) const;
	/** Appends the fields named in Text to a path that starts at Class */
	bool ResolveFields(const UClass* Class, const FString& Text, FMVVMBlueprintPropertyPath& Path, FString& OutError) const;
	bool ParsePath(const FString& Text, const TFunctionRef<UWidget*(const FString&)>& FindWidget, FMVVMBlueprintPropertyPath& Path, FString& OutError) const;
	static TArray<FString> SplitArguments(const FString& Text);
	UMVVMBlueprintView* EditView() const;

	UWidgetBlueprint* Blueprint;
	bool bCheck;
	/** The view models as they are after the lines so far */
	TMap<FName, FMVVMBlueprintViewModelContext> Models;
	/** Bindings of this script, a property can have several */
	TSet<FGuid> Fresh;
};
