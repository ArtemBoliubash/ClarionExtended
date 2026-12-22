// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonWidgetScript.h"
#include "ClaireonWidgetHelpers.h"
#include "Tools/ClaireonSequenceScript.h"
#include "Tools/ClaireonWidgetAnimationHandlers.h"

#include "Animation/WidgetAnimation.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/NamedSlotInterface.h"
#include "Components/PanelSlot.h"
#include "Components/PanelWidget.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "MovieScene.h"
#include "WidgetBlueprint.h"

FClaireonWidgetScript::FClaireonWidgetScript(UWidgetBlueprint* InBlueprint, UWidgetTree* InTree)
	: Blueprint(InBlueprint)
	, Tree(InTree)
	, View(InBlueprint, InBlueprint->WidgetTree != InTree)
{
}

bool FClaireonWidgetScript::IsCopy() const
{
	return Blueprint->WidgetTree != Tree;
}

FString FClaireonWidgetScript::Write(int32 MaxKeys) const
{
	FString Out = View.WriteModels();
	if (Tree->RootWidget)
	{
		WriteWidget(Tree->RootWidget, FString(), Out);
	}
	WriteSlots(Tree, FString(), Out);
	for (UWidgetAnimation* Animation : Blueprint->Animations)
	{
		if (!Animation || !Animation->GetMovieScene())
		{
			continue;
		}
		Out += FString::Printf(TEXT("Animation #%s\n"), *Animation->GetName());
		FClaireonSequenceScript Sequence(Animation);
		Sequence.SetWidgets(Blueprint, Tree);
		TArray<FString> Lines;
		Sequence.Write(MaxKeys).ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			Out += TEXT("  ") + Line + TEXT("\n");
		}
	}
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
	for (const FDelegateEditorBinding& Binding : Blueprint->Bindings)
	{
		if (Binding.ObjectName == Widget->GetName())
		{
			const FString Path = FString::JoinBy(Binding.SourcePath.Segments, TEXT("."), [](const FEditorPropertyPathSegment& Segment) { return Segment.GetMemberName().ToString(); });
			Out += FString::Printf(TEXT("%s%s <- %s\n"), *Deeper, *Binding.PropertyName.ToString(), !Path.IsEmpty() ? *Path : Binding.Kind == EBindingKind::Function ? *(Binding.MemberGuid.IsValid() ? UBlueprint::GetFieldNameFromClassByGuid<UFunction>(Blueprint->SkeletonGeneratedClass, Binding.MemberGuid) : Binding.FunctionName).ToString() : *Binding.SourceProperty.ToString());
		}
	}
	Out += View.WriteBindings(Widget, Deeper);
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

bool FClaireonWidgetScript::SplitAnimations(const FString& Script, FString& OutTree, TArray<FAnimationBlock>& OutBlocks, FString& OutError)
{
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	bool bInside = false;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FString Line = FClaireonPropertyText::CleanLine(Lines[Index]).TrimEnd();
		const bool bIndented = Line.StartsWith(TEXT(" ")) || Line.StartsWith(TEXT("\t"));
		if (!Line.IsEmpty() && !bIndented)
		{
			FString Head = Line;
			const bool bRemove = Head.RemoveFromStart(TEXT("del "));
			bInside = Head.StartsWith(TEXT("Animation "));
			if (bInside)
			{
				FAnimationBlock& Block = OutBlocks.AddDefaulted_GetRef();
				Block.bRemove = bRemove;
				Block.Line = Index + 1;
				FString Error;
				if (!FClaireonTreeText::ParseNodeLine(Head, Block.Head, Error) || (Block.Head.Id.IsEmpty() && Block.Head.Name.IsEmpty()))
				{
					OutError = FString::Printf(TEXT("script line %d: %s"), Index + 1, Error.IsEmpty() ? TEXT("an animation has a name: 'Animation as FadeIn' or 'Animation #FadeIn'") : *Error);
					return false;
				}
				// The numbers of the lines stay right in the errors
				Block.Script = FString::ChrN(Index + 1, TEXT('\n'));
				OutTree += TEXT("\n");
				continue;
			}
		}
		(bInside ? OutBlocks.Last().Script : OutTree) += Lines[Index] + TEXT("\n");
		if (bInside)
		{
			OutTree += TEXT("\n");
		}
	}
	return true;
}

bool FClaireonWidgetScript::RunAnimation(const FAnimationBlock& Block, FString& OutError)
{
	const FString Name = Block.Head.Id.IsEmpty() ? Block.Head.Name : Block.Head.Id;
	UWidgetAnimation* Animation = Claireon::WidgetAnimation::FindWidgetAnimationByName(Blueprint, Name);
	FString Error;
	if (Block.bRemove)
	{
		OutError = FString::Printf(TEXT("script line %d: animation '%s' not found"), Block.Line, *Name);
		bStructure = true;
		++Removed;
		return Animation && (IsCopy() || Claireon::WidgetAnimation::ApplyDeleteAnimation(Blueprint, Name, OutError));
	}
	if (Animation && Block.Head.Id.IsEmpty())
	{
		OutError = FString::Printf(TEXT("script line %d: there is an animation '%s' already, write 'Animation #%s' to edit it"), Block.Line, *Name, *Name);
		return false;
	}
	// Widgets, variables and functions share their names with animations
	const auto IsTaken = [this](const FString& Each)
	{
		return Tree->FindWidget(FName(*Each)) || StaticFindObjectFast(nullptr, Blueprint, FName(*Each)) || FKismetNameValidator(Blueprint).IsValid(Each) != EValidatorResult::Ok;
	};
	if (!Animation && IsTaken(Name))
	{
		OutError = FString::Printf(TEXT("script line %d: the name '%s' is taken or cannot be used"), Block.Line, *Name);
		return false;
	}
	const FString NewName = Block.Head.Id.IsEmpty() ? FString() : Block.Head.Name;
	if (Animation && !NewName.IsEmpty() && NewName != Name)
	{
		const bool bTaken = IsTaken(NewName);
		if (bTaken || (!IsCopy() && !Claireon::WidgetAnimation::ApplyRenameAnimation(Blueprint, Name, NewName, Error)))
		{
			OutError = FString::Printf(TEXT("script line %d: %s"), Block.Line, bTaken ? *FString::Printf(TEXT("the name '%s' is taken or cannot be used"), *NewName) : *Error);
			return false;
		}
		bStructure = true;
	}

	UMovieSceneSequence* Target = Animation;
	const bool bNew = !Animation;
	if (bNew && !IsCopy())
	{
		if (!Claireon::WidgetAnimation::ApplyCreateAnimation(Blueprint, Name, 1.0f, FString(), Animation, OutError))
		{
			return false;
		}
		Target = Animation;
		bStructure = true;
	}
	else if (bNew)
	{
		UWidgetAnimation* Fresh = NewObject<UWidgetAnimation>(GetTransientPackage());
		Fresh->MovieScene = NewObject<UMovieScene>(Fresh);
		Fresh->MovieScene->SetDisplayRate(FFrameRate(20, 1));
		Target = Fresh;
	}
	else if (IsCopy())
	{
		Target = FClaireonSequenceScript::MakeCopy(Animation);
	}
	// A check never makes events in the Blueprint
	FClaireonSequenceScript Sequence(Target, IsCopy() ? (Animation ? Animation : Target) : nullptr);
	Sequence.SetWidgets(Blueprint, Tree);
	if (!Sequence.Run(Block.Script, OutError))
	{
		return false;
	}
	if (!IsCopy())
	{
		Sequence.Finish();
		AnimationReports.Add(FString::Printf(TEXT("%s: %s"), *Animation->GetName(), *Sequence.Report()));
	}
	return true;
}

FDelegateProperty* FClaireonWidgetScript::BindingTarget(const UWidget* Widget, const FString& Name)
{
	FDelegateProperty* Value = FindFProperty<FDelegateProperty>(Widget->GetClass(), FName(*(Name + TEXT("Delegate"))));
	return Value ? Value : FindFProperty<FDelegateProperty>(Widget->GetClass(), FName(*Name));
}

bool FClaireonWidgetScript::RunBinding(const UWidget* Widget, const FString& Name, const FString& Source, FString& OutError)
{
	if (View.IsSource(Source))
	{
		bStructure = true;
		return View.Bind(Widget, Name, Source, [this](const FString& Each) { return Tree->FindWidget(FName(*Each)); }, OutError);
	}
	FDelegateProperty* Target = BindingTarget(Widget, Name);
	if (Source == TEXT("None") && View.Unbind(Widget, Name) && !Target)
	{
		bStructure = true;
		return true;
	}
	if (!Target)
	{
		TArray<FString> Known;
		for (TFieldIterator<FDelegateProperty> It(Widget->GetClass()); It; ++It)
		{
			FString Each = It->GetName();
			Each.RemoveFromEnd(TEXT("Delegate"));
			Known.Add(Each);
		}
		OutError = FString::Printf(TEXT("'%s' of '%s' cannot be bound. These can: %s"), *Name, *Widget->GetName(), *FString::Join(Known, TEXT(", ")));
		return false;
	}
	FDelegateEditorBinding Binding;
	Binding.ObjectName = Widget->GetName();
	Binding.PropertyName = FName(*Name);
	const bool bNone = Source == TEXT("None");
	TArray<FString> Parts;
	Source.ParseIntoArray(Parts, TEXT("."));
	TArray<FFieldVariant> Chain;
	const UStruct* Owner = Blueprint->SkeletonGeneratedClass;
	for (const FString& Part : bNone ? TArray<FString>() : Parts)
	{
		const UClass* Class = Cast<UClass>(Owner);
		UFunction* Function = Class ? Class->FindFunctionByName(FName(*Part)) : nullptr;
		FProperty* Property = Function || !Owner ? nullptr : FindFProperty<FProperty>(Owner, FName(*Part));
		if (!Function && !Property)
		{
			OutError = FString::Printf(TEXT("'%s' has no function or variable '%s'"), Owner ? *Owner->GetName() : *Source, *Part);
			return false;
		}
		Chain.Add(Function ? FFieldVariant(Function) : FFieldVariant(Property));
		if (Function && Parts.Num() == 1)
		{
			Binding.Kind = EBindingKind::Function;
			Binding.FunctionName = Function->GetFName();
			UBlueprint::GetGuidFromClassByFieldName<UFunction>(Function->GetOwnerClass(), Function->GetFName(), Binding.MemberGuid);
		}
		const FProperty* Value = Function ? Function->GetReturnProperty() : Property;
		const FStructProperty* Struct = CastField<FStructProperty>(Value);
		const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Value);
		Owner = Struct ? static_cast<const UStruct*>(Struct->Struct) : Object ? Object->PropertyClass.Get() : nullptr;
	}
	if (!bNone)
	{
		Binding.SourcePath = FEditorPropertyPath(Chain);
		Binding.SourceProperty = Binding.Kind == EBindingKind::Property ? FName(*Parts[0]) : NAME_None;
		FText Reason;
		if (Chain.IsEmpty() || !Binding.SourcePath.Validate(Target, Reason))
		{
			OutError = FString::Printf(TEXT("'%s' cannot take '%s': %s"), *Name, *Source, *Reason.ToString());
			return false;
		}
	}
	if (IsCopy())
	{
		return true;
	}
	if (!bNone)
	{
		Binding.SourcePath.Rebase(Blueprint);
	}
	Blueprint->Bindings.Remove(Binding);
	if (!bNone)
	{
		Blueprint->Bindings.Add(Binding);
	}
	bStructure = true;
	return true;
}

bool FClaireonWidgetScript::Run(const FString& Script, FString& OutError)
{
	FString TreeScript;
	TArray<FAnimationBlock> Blocks;
	if (!SplitAnimations(Script, TreeScript, Blocks, OutError))
	{
		return false;
	}
	const bool bOk = FClaireonTreeText::Run<FPlace>(TreeScript,
		[this](const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& OutPlace, FString& Error)
		{
			return RunNode(Line, Above, OutPlace, Error);
		},
		[this](const FPlace& Place, const FString& Line, FString& Error)
		{
			if (FClaireonTreeText::IsOutLink(Line) && Place.Slot.IsNone())
			{
				++ValuesSet;
				bStructure = true;
				return View.SetAction(Place.Model.IsEmpty() ? TEXT("#") + Place.Widget->GetName() : Place.Model, Line, [this](const FString& Each) { return Tree->FindWidget(FName(*Each)); }, Error);
			}
			if (!Place.Model.IsEmpty())
			{
				++ValuesSet;
				bStructure = true;
				return View.SetModel(Place.Model, Line, Error);
			}
			if (!Place.Widget || !Place.Slot.IsNone())
			{
				Error = TEXT("a named slot has no values, only a widget in it");
				return false;
			}
			FString Name;
			FString Value;
			if (FClaireonTreeText::IsLink(Line))
			{
				Line.Split(TEXT("<-"), &Name, &Value);
				++ValuesSet;
				return RunBinding(Place.Widget, Name.TrimStartAndEnd(), Value.TrimStartAndEnd(), Error);
			}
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
	if (!bOk)
	{
		return false;
	}
	// Behind the tree, they can name new widgets
	for (const FAnimationBlock& Block : Blocks)
	{
		if (!RunAnimation(Block, OutError))
		{
			return false;
		}
	}
	return true;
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
	const UClass* Model = Above || Line.Class.IsEmpty() ? nullptr : FClaireonWidgetViewText::FindModelClass(Line.Class);
	if (Model || (!Above && Line.Class.IsEmpty() && View.HasModel(Name)))
	{
		OutPlace.Model = Name;
		bStructure = bStructure || !View.HasModel(Name);
		if (Name.IsEmpty() || (View.HasModel(Name) && !Line.Name.IsEmpty()))
		{
			OutError = Name.IsEmpty() ? TEXT("a view model needs a name: 'Class as Name'") : *FString::Printf(TEXT("there is a view model '%s' already, write '#%s' to edit it"), *Name, *Name);
			return false;
		}
		if (!View.HasModel(Name) && Tree->FindWidget(FName(*Name)))
		{
			OutError = FString::Printf(TEXT("the name '%s' is taken"), *Name);
			return false;
		}
		return View.HasModel(Name) || View.AddModel(Model, Name, OutError);
	}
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
	if (View.HasModel(Name))
	{
		View.RemoveModel(Name);
		bStructure = true;
		++Removed;
		return true;
	}
	UWidget* Widget = Tree->FindWidget(FName(*Name));
	if (!Widget)
	{
		OutError = FString::Printf(TEXT("widget reference '#%s' not found, widgetbp_get_text shows the names"), *Name);
		return false;
	}
	TArray<UWidget*> Gone;
	UWidgetTree::ForWidgetAndChildren(Widget, [&Gone](UWidget* Child) { Gone.Add(Child); });
	// Taking a conversion away compiles the Blueprint, the widgets are still needed then
	for (const UWidget* Child : IsCopy() ? TArray<UWidget*>() : Gone)
	{
		View.Unbind(Child, FString());
	}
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
	for (const FString& Each : AnimationReports)
	{
		Out += TEXT("\n") + Each;
	}
	return Out;
}
