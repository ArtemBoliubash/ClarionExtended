// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonWidgetScript.h"
#include "ClaireonWidgetHelpers.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/NamedSlotInterface.h"
#include "Components/PanelSlot.h"
#include "Components/PanelWidget.h"
#include "WidgetBlueprint.h"

FClaireonWidgetScript::FClaireonWidgetScript(UWidgetBlueprint* InBlueprint, UWidgetTree* InTree)
	: Blueprint(InBlueprint)
	, Tree(InTree)
{
}

bool FClaireonWidgetScript::IsCopy() const
{
	return Blueprint->WidgetTree != Tree;
}

FString FClaireonWidgetScript::Write() const
{
	FString Out;
	if (Tree->RootWidget)
	{
		WriteWidget(Tree->RootWidget, FString(), Out);
	}
	WriteSlots(Tree, FString(), Out);
	return Out;
}

void FClaireonWidgetScript::WriteWidget(const UWidget* Widget, const FString& Indent, FString& Out) const
{
	const UClass* Class = Widget->GetClass();
	const FString Deeper = Indent + TEXT("  ");
	Out += FString::Printf(TEXT("%s%s #%s\n"), *Indent, Class->IsNative() ? *Class->GetName() : *Class->GetPackage()->GetName(), *Widget->GetName());
	if (Widget->bIsVariable != Class->GetDefaultObject<UWidget>()->bIsVariable)
	{
		Out += FString::Printf(TEXT("%sbIsVariable = %s\n"), *Deeper, Widget->bIsVariable ? TEXT("True") : TEXT("False"));
	}
	TArray<FString> Lines;
	FClaireonPropertyText::Write(Widget, Deeper).ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		// The panel makes the slot, only its values are a choice
		if (!Line.StartsWith(Deeper + TEXT("Slot = ")))
		{
			Out += Line + TEXT("\n");
		}
	}
	WriteSlots(Widget, Deeper, Out);
	if (const UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
	{
		for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
		{
			if (const UWidget* Child = Panel->GetChildAt(Index))
			{
				WriteWidget(Child, Deeper, Out);
			}
		}
	}
}

void FClaireonWidgetScript::WriteSlots(const UObject* Host, const FString& Indent, FString& Out) const
{
	const INamedSlotInterface* Slots = Cast<INamedSlotInterface>(Host);
	TArray<FName> Names;
	if (Slots)
	{
		Slots->GetSlotNames(Names);
	}
	for (const FName Name : Names)
	{
		if (const UWidget* Content = Slots->GetContentForSlot(Name))
		{
			Out += FString::Printf(TEXT("%sslot #%s\n"), *Indent, *Name.ToString());
			WriteWidget(Content, Indent + TEXT("  "), Out);
		}
	}
}

bool FClaireonWidgetScript::Run(const FString& Script, FString& OutError)
{
	return FClaireonTreeText::Run<FPlace>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& OutPlace, FString& Error)
		{
			return RunNode(Line, Above, OutPlace, Error);
		},
		[this](const FPlace& Place, const FString& Line, FString& Error)
		{
			if (!Place.Widget || !Place.Slot.IsNone())
			{
				Error = TEXT("a named slot has no values, only a widget in it");
				return false;
			}
			FString Name;
			FString Value;
			Line.Split(TEXT("="), &Name, &Value);
			Name.TrimEndInline();
			if (Name == TEXT("Slot"))
			{
				Error = TEXT("the panel makes the slot, set its values as 'Slot.Name = value'");
				return false;
			}
			if (Name.StartsWith(TEXT("Slot.")) && !Place.Widget->Slot)
			{
				Error = FString::Printf(TEXT("'%s' is in no panel, so it has no slot"), *Place.Widget->GetName());
				return false;
			}
			UObject* Target = Name.StartsWith(TEXT("Slot.")) ? static_cast<UObject*>(Place.Widget->Slot) : Place.Widget;
			Target->SetFlags(RF_Transactional);
			Target->Modify();
			++ValuesSet;
			return FClaireonPropertyText::Apply(Target, Target == Place.Widget ? Line : Line.Mid(5), Error);
		},
		[this](const FString& Id, FString& Error)
		{
			return Remove(Id, Error);
		}, OutError);
}

bool FClaireonWidgetScript::RunNode(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& OutPlace, FString& OutError)
{
	if (Line.Class == TEXT("slot"))
	{
		OutPlace.Widget = Above ? Above->Widget : nullptr;
		OutPlace.Slot = FName(*(Line.Id.IsEmpty() ? Line.Name : Line.Id));
		const UObject* Host = Above ? static_cast<const UObject*>(Above->Widget) : Tree;
		TArray<FName> Names;
		if (const INamedSlotInterface* Slots = Cast<INamedSlotInterface>(Host))
		{
			Slots->GetSlotNames(Names);
		}
		if (!Names.Contains(OutPlace.Slot))
		{
			OutError = FString::Printf(TEXT("named slot '%s' not found. Slots here: %s"), *OutPlace.Slot.ToString(), *FString::JoinBy(Names, TEXT(", "), [](const FName Name) { return Name.ToString(); }));
			return false;
		}
		return true;
	}

	const FString Name = Line.Id.IsEmpty() ? Line.Name : Line.Id;
	UWidget* Widget = Name.IsEmpty() ? nullptr : Tree->FindWidget(FName(*Name));
	if (Widget && !Line.Name.IsEmpty())
	{
		OutError = FString::Printf(TEXT("the tree has a widget '%s' already, write '#%s' to edit it"), *Name, *Name);
		return false;
	}
	UClass* Class = Line.Class.IsEmpty() ? nullptr : FindWidgetClass(Line.Class, OutError);
	if (!Class && !Line.Class.IsEmpty())
	{
		return false;
	}
	if (Widget)
	{
		if (Class && Widget->GetClass() != Class)
		{
			OutError = FString::Printf(TEXT("widget '%s' is a %s, not a %s"), *Name, *Widget->GetClass()->GetName(), *Class->GetName());
			return false;
		}
		OutPlace.Widget = Widget;
		FPlace Now;
		const bool bPlaced = FindPlace(Widget, Now);
		const bool bStays = !Above || (bPlaced && Now.Widget == Above->Widget && Now.Slot == Above->Slot);
		if (bStays && Line.Index == INDEX_NONE)
		{
			return true;
		}
		++Moved;
		return Attach(Widget, Above, Line.Index, OutError);
	}
	if (!Class)
	{
		OutError = FString::Printf(TEXT("widget reference '#%s' not found, widgetbp_get_text shows the names"), *Name);
		return false;
	}
	if (!Name.IsEmpty() && StaticFindObjectFast(nullptr, Tree, FName(*Name)))
	{
		OutError = FString::Printf(TEXT("the name '%s' is taken"), *Name);
		return false;
	}
	Widget = ClaireonWidgetHelpers::CreateWidget(Tree, Class, Name.IsEmpty() ? NAME_None : FName(*Name));
	UUserWidget* UserWidget = Cast<UUserWidget>(Widget);
	if (!Widget || (UserWidget && !Blueprint->IsWidgetFreeFromCircularReferences(UserWidget)))
	{
		OutError = FString::Printf(TEXT("cannot add a '%s' here, it would contain itself"), *Class->GetName());
		return false;
	}
	Widget->SetFlags(RF_Transactional);
	OutPlace.Widget = Widget;
	NewWidgets.Add(Widget);
	return Attach(Widget, Above, Line.Index, OutError);
}

UClass* FClaireonWidgetScript::FindWidgetClass(const FString& Name, FString& OutError) const
{
	FString Path = Name;
	if (Path.StartsWith(TEXT("/")) && !Path.Contains(TEXT(".")))
	{
		Path += TEXT(".") + FPackageName::GetShortName(Path) + TEXT("_C");
	}
	FString Reason;
	UClass* Class = ClaireonWidgetHelpers::ResolveWidgetClass(Path, Reason);
	if (!Class || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = Class ? FString::Printf(TEXT("widget class '%s' is abstract"), *Name) : FString::Printf(TEXT("widget class '%s' not found: %s"), *Name, *Reason);
		return nullptr;
	}
	return Class;
}

bool FClaireonWidgetScript::FindPlace(const UWidget* Widget, FPlace& OutPlace) const
{
	if (UPanelWidget* Panel = Widget->GetParent())
	{
		OutPlace.Widget = Panel;
		return true;
	}
	bool bFound = false;
	const auto Look = [&](UObject* Host, UWidget* HostWidget)
	{
		const INamedSlotInterface* Slots = Cast<INamedSlotInterface>(Host);
		TArray<FName> Names;
		if (Slots)
		{
			Slots->GetSlotNames(Names);
		}
		for (const FName Name : Names)
		{
			if (Slots->GetContentForSlot(Name) == Widget)
			{
				OutPlace.Widget = HostWidget;
				OutPlace.Slot = Name;
				bFound = true;
			}
		}
	};
	Look(Tree, nullptr);
	Tree->ForEachWidget([&Look](UWidget* Host) { Look(Host, Host); });
	return bFound;
}

void FClaireonWidgetScript::Detach(UWidget* Widget)
{
	if (Tree->RootWidget == Widget)
	{
		Tree->RootWidget = nullptr;
		return;
	}
	FPlace Place;
	if (!FindPlace(Widget, Place))
	{
		return;
	}
	if (Place.Slot.IsNone())
	{
		Place.Widget->SetFlags(RF_Transactional);
		Place.Widget->Modify();
		Widget->RemoveFromParent();
		return;
	}
	UObject* Host = Place.Widget ? static_cast<UObject*>(Place.Widget) : Tree;
	Host->Modify();
	Cast<INamedSlotInterface>(Host)->SetContentForSlot(Place.Slot, nullptr);
}

bool FClaireonWidgetScript::Attach(UWidget* Widget, const FPlace* Above, int32 Index, FString& OutError)
{
	if (!Above)
	{
		if (Tree->RootWidget && Tree->RootWidget != Widget)
		{
			OutError = FString::Printf(TEXT("the tree has a root already, indent the line under '#%s' or another panel"), *Tree->RootWidget->GetName());
			return false;
		}
		Tree->RootWidget = Widget;
		return true;
	}
	bool bInside = Above->Widget == Widget;
	UWidgetTree::ForWidgetAndChildren(Widget, [&bInside, Above](UWidget* Child) { bInside = bInside || Child == Above->Widget; });
	if (bInside)
	{
		OutError = FString::Printf(TEXT("cannot move '%s' into itself"), *Widget->GetName());
		return false;
	}

	if (!Above->Slot.IsNone())
	{
		UObject* Host = Above->Widget ? static_cast<UObject*>(Above->Widget) : Tree;
		INamedSlotInterface* Slots = Cast<INamedSlotInterface>(Host);
		const UWidget* Content = Slots->GetContentForSlot(Above->Slot);
		if (Content && Content != Widget)
		{
			OutError = FString::Printf(TEXT("named slot '%s' holds '%s' already"), *Above->Slot.ToString(), *Content->GetName());
			return false;
		}
		Detach(Widget);
		Host->SetFlags(RF_Transactional);
		Host->Modify();
		Slots->SetContentForSlot(Above->Slot, Widget);
		return true;
	}

	UPanelWidget* Panel = Cast<UPanelWidget>(Above->Widget);
	if (!Panel)
	{
		OutError = FString::Printf(TEXT("'%s' is a %s and holds no widgets"), *Above->Widget->GetName(), *Above->Widget->GetClass()->GetName());
		return false;
	}
	Panel->SetFlags(RF_Transactional);
	Panel->Modify();
	if (Widget->GetParent() == Panel)
	{
		Panel->ShiftChild(Index, Widget);
		return true;
	}
	if (!Panel->CanAddMoreChildren())
	{
		OutError = FString::Printf(TEXT("'%s' is a %s and holds only one widget"), *Panel->GetName(), *Panel->GetClass()->GetName());
		return false;
	}
	// Placement values stay when the new panel has the same kind of slot
	UPanelSlot* OldSlot = Widget->Slot;
	Detach(Widget);
	const int32 At = Index == INDEX_NONE ? Panel->GetChildrenCount() : Index;
	UPanelSlot* Slot = Panel->InsertChildAt(At, Widget);
	for (TFieldIterator<FProperty> It(Slot && OldSlot && Slot->GetClass() == OldSlot->GetClass() ? Slot->GetClass() : nullptr); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Edit))
		{
			It->CopyCompleteValue_InContainer(Slot, OldSlot);
		}
	}
	OutError = FString::Printf(TEXT("'%s' does not take '%s'"), *Panel->GetName(), *Widget->GetName());
	return Slot != nullptr;
}

bool FClaireonWidgetScript::Remove(const FString& Name, FString& OutError)
{
	UWidget* Widget = Tree->FindWidget(FName(*Name));
	if (!Widget)
	{
		OutError = FString::Printf(TEXT("widget reference '#%s' not found, widgetbp_get_text shows the names"), *Name);
		return false;
	}
	TArray<UWidget*> Gone;
	UWidgetTree::ForWidgetAndChildren(Widget, [&Gone](UWidget* Child) { Gone.Add(Child); });
	Detach(Widget);
	for (UWidget* Child : Gone)
	{
		NewWidgets.Remove(Child);
		if (!IsCopy())
		{
			const FString ChildName = Child->GetName();
			Blueprint->Bindings.RemoveAll([&ChildName](const FDelegateEditorBinding& Binding) { return Binding.ObjectName == ChildName; });
		}
	}
	ClaireonWidgetHelpers::TrashRemovedWidget(IsCopy() ? nullptr : Blueprint, Widget);
	Removed += Gone.Num();
	return true;
}

FString FClaireonWidgetScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d widget(s) added, %d value(s) set, %d moved, %d removed"), NewWidgets.Num(), ValuesSet, Moved, Removed);
	if (!NewWidgets.IsEmpty())
	{
		Out += TEXT("\nnew: ") + FString::JoinBy(NewWidgets, TEXT(", "), [](const UWidget* Widget) { return Widget->GetName(); });
	}
	return Out;
}
