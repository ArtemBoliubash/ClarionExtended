// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonAnimNodeText.h"
#include "Tools/ClaireonPropertyText.h"
#include "ClaireonBlueprintHelpers.h"
#include "AnimGraphNode_Base.h"
#include "AnimGraphNodeBinding.h"
#include "AnimGraphNode_BlendListBase.h"
#include "AnimGraphNode_BlendListByEnum.h"
#include "AnimGraphNode_CustomProperty.h"
#include "AnimGraphNode_LayeredBoneBlend.h"
#include "AnimGraphNode_SaveCachedPose.h"
#include "AnimGraphNode_StateMachineBase.h"
#include "AnimGraphNode_UseCachedPose.h"
#include "Animation/AnimBlueprint.h"
#include "AnimationStateMachineGraph.h"
#include "AnimNodes/AnimNode_BlendListBase.h"
#include "EdGraphSchema_K2.h"
#include "Features/IModularFeatures.h"
#include "IPropertyAccessEditor.h"
#include "Kismet2/BlueprintEditorUtils.h"

bool FClaireonAnimNodeText::IsAccess(const UEdGraphNode* Node)
{
	return Node && Node->GetClass()->GetFName() == TEXT("K2Node_PropertyAccess");
}

FName FClaireonAnimNodeText::BaseName(const FString& Name)
{
	int32 End = 0;
	while (End < Name.Len() && Name[End] != TEXT('.') && Name[End] != TEXT('['))
	{
		++End;
	}
	return FName(FName(*Name.Left(End)), 0);
}

TMap<FName, FAnimGraphNodePropertyBinding>* FClaireonAnimNodeText::Bindings(const UAnimGraphNode_Base* Node)
{
	UObject* Binding = const_cast<UAnimGraphNode_Base*>(Node)->GetMutableBinding();
	const FMapProperty* Property = Binding ? FindFProperty<FMapProperty>(Binding->GetClass(), TEXT("PropertyBindings")) : nullptr;
	return Property ? Property->ContainerPtrToValuePtr<TMap<FName, FAnimGraphNodePropertyBinding>>(Binding) : nullptr;
}

FString FClaireonAnimNodeText::AccessPath(const UEdGraphNode* Node)
{
	const FArrayProperty* Property = IsAccess(Node) ? FindFProperty<FArrayProperty>(Node->GetClass(), TEXT("Path")) : nullptr;
	return Property ? FString::Join(*Property->ContainerPtrToValuePtr<TArray<FString>>(Node), TEXT(".")) : FString();
}

FString FClaireonAnimNodeText::ExtraWord(const UEdGraphNode* Node)
{
	return Node->IsA<UAnimGraphNode_StateMachineBase>() ? TEXT("Name") : Node->IsA<UAnimGraphNode_UseCachedPose>() ? TEXT("Cache") : IsAccess(Node) ? TEXT("Path") : TEXT("");
}

FString FClaireonAnimNodeText::Write(const UEdGraphNode* Node)
{
	const FString Indent = TEXT("  ");
	if (IsAccess(Node))
	{
		return Indent + TEXT("Path = ") + AccessPath(Node) + TEXT("\n");
	}
	const UAnimGraphNode_Base* Anim = Cast<UAnimGraphNode_Base>(Node);
	const FStructProperty* Inner = Anim ? Anim->GetFNodeProperty() : nullptr;
	if (!Inner)
	{
		return FString();
	}
	FString Out;
	if (const UAnimGraphNode_StateMachineBase* Machine = Cast<UAnimGraphNode_StateMachineBase>(Node))
	{
		Out += Indent + TEXT("Name = ") + GetNameSafe(Machine->EditorStateMachineGraph) + TEXT("\n");
	}
	if (const UAnimGraphNode_UseCachedPose* Use = Cast<UAnimGraphNode_UseCachedPose>(Node))
	{
		const FStrProperty* Name = FindFProperty<FStrProperty>(Use->GetClass(), TEXT("NameOfCache"));
		Out += Indent + TEXT("Cache = ") + (Use->SaveCachedPoseNode.IsValid() ? Use->SaveCachedPoseNode->CacheName : Name->GetPropertyValue_InContainer(Use)) + TEXT("\n");
	}
	if (const UAnimGraphNode_BlendListByEnum* Blend = Cast<UAnimGraphNode_BlendListByEnum>(Node))
	{
		const FArrayProperty* Entries = FindFProperty<FArrayProperty>(Blend->GetClass(), TEXT("VisibleEnumEntries"));
		Out += Indent + TEXT("Enum = ") + GetPathNameSafe(Blend->GetEnum()) + TEXT("\n");
		TArray<FString> Names;
		for (const FName& Entry : *Entries->ContainerPtrToValuePtr<TArray<FName>>(Blend))
		{
			FString Name = Entry.ToString();
			Name.Split(TEXT("::"), nullptr, &Name);
			Names.Add(Name);
		}
		Out += Names.IsEmpty() ? FString() : Indent + TEXT("Entries = ") + FString::Join(Names, TEXT(", ")) + TEXT("\n");
	}

	// Pins show their own values, poses are links
	TSet<FName> Skip;
	for (const UEdGraphPin* Pin : Anim->Pins)
	{
		if (Pin && !Pin->bHidden)
		{
			Skip.Add(BaseName(Pin->PinName.ToString()));
		}
	}
	for (TFieldIterator<FProperty> It(Inner->Struct); It; ++It)
	{
		const FArrayProperty* Array = CastField<FArrayProperty>(*It);
		const FStructProperty* Struct = CastField<FStructProperty>(Array ? Array->Inner : *It);
		if (Struct && Struct->Struct->IsChildOf(FPoseLinkBase::StaticStruct()))
		{
			Skip.Add(It->GetFName());
		}
	}
	Out += FClaireonPropertyText::WriteStruct(Inner->Struct, Inner->ContainerPtrToValuePtr<void>(Anim), Anim, Indent, Skip);

	Skip = { Inner->GetFName(), TEXT("ShowPinForProperties"), TEXT("Binding"), TEXT("NodeComment") };
	for (TFieldIterator<FStructProperty> It(Anim->GetClass()); It; ++It)
	{
		if (It->Struct == FMemberReference::StaticStruct())
		{
			const FMemberReference& Function = *It->ContainerPtrToValuePtr<FMemberReference>(Anim);
			Skip.Add(It->GetFName());
			if (!Function.GetMemberName().IsNone())
			{
				const FString Owner = Function.IsSelfContext() ? FString() : GetNameSafe(Function.GetMemberParentClass()) + TEXT(".");
				Out += Indent + It->GetName() + TEXT(" = ") + Owner + Function.GetMemberName().ToString() + TEXT("\n");
			}
		}
	}
	Out += FClaireonPropertyText::Write(Anim, Indent, Skip);
	if (const TMap<FName, FAnimGraphNodePropertyBinding>* Map = Bindings(Anim))
	{
		for (const TPair<FName, FAnimGraphNodePropertyBinding>& Pair : *Map)
		{
			const FString Context = Pair.Value.ContextId.IsNone() ? FString() : TEXT(", ") + Pair.Value.ContextId.ToString();
			// A variable of a linked graph or rig is kept as '__CustomProperty_Name_NodeGuid'
			FString Name = Pair.Key.ToString();
			if (Name.RemoveFromStart(TEXT("__CustomProperty_")))
			{
				Name.LeftChopInline(33);
			}
			Out += FString::Printf(TEXT("%s%s <- bind(%s%s)\n"), *Indent, *Name, *FString::Join(Pair.Value.PropertyPath, TEXT(".")), *Context);
		}
	}
	return Out;
}

bool FClaireonAnimNodeText::IsSetting(const UEdGraphNode* Node, const FString& Name)
{
	if (!Node || Node->FindPin(FName(*Name), EGPD_Input))
	{
		return false;
	}
	const FString Extra = ExtraWord(Node);
	if (!Extra.IsEmpty() && Name == Extra)
	{
		return true;
	}
	if (Node->IsA<UAnimGraphNode_BlendListByEnum>() && (Name == TEXT("Enum") || Name == TEXT("Entries")))
	{
		return true;
	}
	const UAnimGraphNode_Base* Anim = Cast<UAnimGraphNode_Base>(Node);
	const FStructProperty* Inner = Anim ? Anim->GetFNodeProperty() : nullptr;
	const FName Base = BaseName(Name);
	return Inner && (FindFProperty<FProperty>(Inner->Struct, Base) || FindFProperty<FProperty>(Anim->GetClass(), Base));
}

bool FClaireonAnimNodeText::Set(UEdGraphNode* Node, const FString& Name, const FString& Value, FString& OutError)
{
	Node->Modify();
	if (IsAccess(Node))
	{
		return SetAccessPath(Node, Value, OutError);
	}
	UAnimGraphNode_Base* Anim = CastChecked<UAnimGraphNode_Base>(Node);
	const FStructProperty* Inner = Anim->GetFNodeProperty();
	const FName Base = BaseName(Name);
	// The node has its functions twice, the ones of the class are the source
	FStructProperty* Struct = FindFProperty<FStructProperty>(Anim->GetClass(), Base);
	const bool bInner = !Struct && FindFProperty<FProperty>(Inner->Struct, Base);
	bool bDone = false;
	if (Node->IsA<UAnimGraphNode_StateMachineBase>() && Name == TEXT("Name"))
	{
		UAnimationStateMachineGraph* Graph = CastChecked<UAnimGraphNode_StateMachineBase>(Node)->EditorStateMachineGraph;
		if (Graph->GetName() == Value)
		{
			return true;
		}
		TArray<UEdGraph*> Graphs;
		Anim->GetAnimBlueprint()->GetAllGraphs(Graphs);
		if (Graphs.ContainsByPredicate([Graph, &Value](const UEdGraph* Other) { return Other != Graph && Other->GetName() == Value; }))
		{
			OutError = FString::Printf(TEXT("the name '%s' is taken by another graph"), *Value);
			return false;
		}
		Anim->OnRenameNode(Value);
		return true;
	}
	if (Node->IsA<UAnimGraphNode_UseCachedPose>() && Name == TEXT("Cache"))
	{
		return SetCache(Anim, Value, OutError);
	}
	if (Node->IsA<UAnimGraphNode_BlendListByEnum>() && Name == TEXT("Enum"))
	{
		UEnum* Enum = Value.Contains(TEXT("/")) ? LoadObject<UEnum>(nullptr, *Value) : FindFirstObject<UEnum>(*Value);
		if (!Enum)
		{
			OutError = FString::Printf(TEXT("enum '%s' not found"), *Value);
			return false;
		}
		CastChecked<UAnimGraphNode_BlendListByEnum>(Node)->ReloadEnum(Enum);
		bDone = true;
	}
	else if (Node->IsA<UAnimGraphNode_BlendListByEnum>() && Name == TEXT("Entries"))
	{
		bDone = SetEnumEntries(Anim, Value, OutError);
	}
	else if (Struct && Struct->Struct == FMemberReference::StaticStruct())
	{
		return SetFunction(Anim, Struct, Value, OutError);
	}
	else
	{
		bDone = FClaireonPropertyText::Apply(Anim, (bInner ? Inner->GetName() + TEXT(".") : FString()) + Name + TEXT(" = ") + Value, OutError);
	}
	if (bDone)
	{
		Anim->ReconstructNode();
	}
	return bDone;
}

bool FClaireonAnimNodeText::SetAccessPath(UEdGraphNode* Node, const FString& Path, FString& OutError)
{
	const FArrayProperty* Property = FindFProperty<FArrayProperty>(Node->GetClass(), TEXT("Path"));
	TArray<FString>& Target = *Property->ContainerPtrToValuePtr<TArray<FString>>(Node);
	Path.ParseIntoArray(Target, TEXT("."));
	const UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForNodeChecked(Node);
	FProperty* Leaf = nullptr;
	int32 Index = INDEX_NONE;
	const IPropertyAccessEditor& Editor = IModularFeatures::Get().GetModularFeature<IPropertyAccessEditor>("PropertyAccessEditor");
	if (Editor.ResolvePropertyAccess(Blueprint->SkeletonGeneratedClass, Target, Leaf, Index).Result != EPropertyAccessResolveResult::Succeeded)
	{
		OutError = FString::Printf(TEXT("'%s' is not a variable or function path of this Blueprint"), *Path);
		return false;
	}
	Node->ReconstructNode();
	return true;
}

bool FClaireonAnimNodeText::SetFunction(UAnimGraphNode_Base* Node, FStructProperty* Property, const FString& Value, FString& OutError)
{
	FMemberReference& Reference = *Property->ContainerPtrToValuePtr<FMemberReference>(Node);
	FString Owner;
	FString Name = Value;
	Value.Split(TEXT("."), &Owner, &Name);
	const UBlueprint* Blueprint = Node->GetBlueprint();
	const UFunction* Function = Owner.IsEmpty() ? Blueprint->SkeletonGeneratedClass->FindFunctionByName(FName(*Name)) : nullptr;
	const UClass* Class = Owner.IsEmpty() ? nullptr : FindFirstObject<UClass>(*Owner);
	Function = Class ? Class->FindFunctionByName(FName(*Name)) : Function;
	if (Value == TEXT("None"))
	{
		Reference = FMemberReference();
	}
	else if (!Function)
	{
		OutError = FString::Printf(TEXT("function '%s' not found"), *Value);
		return false;
	}
	else
	{
		Reference.SetFromField<UFunction>(Function, Class == nullptr);
	}
	FPropertyChangedEvent Event(Property);
	Node->PostEditChangeProperty(Event);
	return true;
}

bool FClaireonAnimNodeText::SetEnumEntries(UAnimGraphNode_Base* Node, const FString& Value, FString& OutError)
{
	UAnimGraphNode_BlendListByEnum* Blend = CastChecked<UAnimGraphNode_BlendListByEnum>(Node);
	const UEnum* Enum = Blend->GetEnum();
	TArray<FString> Names;
	Value.ParseIntoArray(Names, TEXT(","));
	TArray<FName> Entries;
	for (const FString& Name : Names)
	{
		const int32 Index = Enum ? Enum->GetIndexByNameString(Name.TrimStartAndEnd()) : INDEX_NONE;
		if (Index == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("'%s' has no entry '%s', set 'Enum' first"), *GetNameSafe(Enum), *Name.TrimStartAndEnd());
			return false;
		}
		Entries.Add(Enum->GetNameByIndex(Index));
	}
	const FArrayProperty* Property = FindFProperty<FArrayProperty>(Blend->GetClass(), TEXT("VisibleEnumEntries"));
	*Property->ContainerPtrToValuePtr<TArray<FName>>(Blend) = Entries;
	// The first pose is the default one, each entry has its own after it
	const FArrayProperty* Poses = FindFProperty<FArrayProperty>(Blend->GetFNodeType(), TEXT("BlendPose"));
	while (FScriptArrayHelper(Poses, Poses->ContainerPtrToValuePtr<void>(Blend->GetFNode())).Num() < Entries.Num() + 1)
	{
		Blend->Node.AddPose();
	}
	while (FScriptArrayHelper(Poses, Poses->ContainerPtrToValuePtr<void>(Blend->GetFNode())).Num() > Entries.Num() + 1)
	{
		Blend->Node.RemovePose(Entries.Num() + 1);
	}
	return true;
}

bool FClaireonAnimNodeText::SetCache(UAnimGraphNode_Base* Node, const FString& Value, FString& OutError)
{
	TArray<UAnimGraphNode_SaveCachedPose*> Saved;
	FBlueprintEditorUtils::GetAllNodesOfClass(Node->GetBlueprint(), Saved);
	TArray<FString> Known;
	for (UAnimGraphNode_SaveCachedPose* Save : Saved)
	{
		if (Save->CacheName == Value)
		{
			UAnimGraphNode_UseCachedPose* Use = CastChecked<UAnimGraphNode_UseCachedPose>(Node);
			Use->SaveCachedPoseNode = Save;
			FindFProperty<FStrProperty>(Use->GetClass(), TEXT("NameOfCache"))->SetPropertyValue_InContainer(Use, Value);
			return true;
		}
		Known.Add(Save->CacheName);
	}
	OutError = FString::Printf(TEXT("no saved pose '%s', there are: %s"), *Value, Known.IsEmpty() ? TEXT("none") : *FString::Join(Known, TEXT(", ")));
	return false;
}

bool FClaireonAnimNodeText::Bind(UEdGraphNode* Node, const FString& Name, const FString& Path, FString& OutError)
{
	UAnimGraphNode_Base* Anim = Cast<UAnimGraphNode_Base>(Node);
	TMap<FName, FAnimGraphNodePropertyBinding>* Map = Anim ? Bindings(Anim) : nullptr;
	if (!Map)
	{
		OutError = TEXT("only anim graph nodes can be bound, use access(Path) for other pins");
		return false;
	}
	FName Key(*Name);
	const FName Base = BaseName(Name);
	const FProperty* Target = FindFProperty<FProperty>(Anim->GetFNodeType(), Base);
	const UAnimGraphNode_CustomProperty* Custom = Target ? nullptr : Cast<UAnimGraphNode_CustomProperty>(Anim);
	if (Custom)
	{
		Key = FName(*Custom->GetPinTargetVariableName(FName(*Name)));
		Target = Custom->GetTargetClass() ? FindFProperty<FProperty>(Custom->GetTargetClass(), FName(*Name)) : nullptr;
		ShowPin(Anim, Name, true);
	}
	const FAnimGraphNodePropertyBinding* Old = Map->Find(Key);
	if (Old && FString::Join(Old->PropertyPath, TEXT(".")) == Path)
	{
		return true;
	}
	UEdGraphPin* Pin = Anim->FindPin(FName(*Name), EGPD_Input);
	if (!Target && !(Custom && Pin) && !Old)
	{
		OutError = FString::Printf(TEXT("the node has no property '%s'"), *Name);
		return false;
	}
	Anim->Modify();
	Anim->GetMutableBinding()->Modify();
	if (Path == TEXT("None"))
	{
		Map->Remove(Key);
		Anim->ReconstructNode();
		return true;
	}
	FAnimGraphNodePropertyBinding Binding;
	FString PathText = Path;
	FString Context;
	if (Path.Split(TEXT(","), &PathText, &Context))
	{
		Binding.ContextId = FName(*Context.TrimStartAndEnd());
	}
	PathText.TrimStartAndEnd().ParseIntoArray(Binding.PropertyPath, TEXT("."));
	const FArrayProperty* Array = CastField<FArrayProperty>(Target);
	if (Array && Key != Base)
	{
		Binding.ArrayIndex = Key.GetNumber() - 1;
		Target = Array->Inner;
	}
	const UClass* Class = Anim->GetBlueprint()->SkeletonGeneratedClass;
	const IPropertyAccessEditor& Editor = IModularFeatures::Get().GetModularFeature<IPropertyAccessEditor>("PropertyAccessEditor");
	FProperty* Leaf = nullptr;
	int32 Index = INDEX_NONE;
	bool bFunction = false;
	IPropertyAccessEditor::FResolvePropertyAccessArgs Args;
	Args.PropertyFunction = [&bFunction](int32, FProperty*, int32) { bFunction = false; };
	Args.FunctionFunction = [&bFunction](int32, UFunction*, FProperty*) { bFunction = true; };
	if (Editor.ResolvePropertyAccess(Class, Binding.PropertyPath, Leaf, Index).Result != EPropertyAccessResolveResult::Succeeded || !Leaf)
	{
		OutError = FString::Printf(TEXT("'%s' is not a variable or function path of this Blueprint"), *PathText.TrimStartAndEnd());
		return false;
	}
	Editor.ResolvePropertyAccess(Class, Binding.PropertyPath, Args);
	const FArrayProperty* LeafArray = Index == INDEX_NONE ? nullptr : CastField<FArrayProperty>(Leaf);
	const FProperty* Source = LeafArray ? LeafArray->Inner : Leaf;
	FEdGraphPinType SourceType;
	GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(Source, SourceType);
	// Inputs of a rig have a pin but no property
	const EPropertyAccessCompatibility Fit = Target ? Editor.GetPropertyCompatibility(Source, Target)
		: Pin ? Editor.GetPinTypeCompatibility(SourceType, Pin->PinType) : EPropertyAccessCompatibility::Incompatible;
	if (Fit == EPropertyAccessCompatibility::Incompatible)
	{
		OutError = FString::Printf(TEXT("'%s' is a %s and does not fit '%s'%s"), *PathText.TrimStartAndEnd(), *Source->GetCPPType(), *Name,
			Target ? *FString::Printf(TEXT(" (%s)"), *Target->GetCPPType()) : TEXT(""));
		return false;
	}
	Binding.PropertyName = Key;
	Binding.PathAsText = Editor.MakeTextPath(Binding.PropertyPath, Class);
	Binding.Type = bFunction ? EAnimGraphNodePropertyBindingType::Function : EAnimGraphNodePropertyBindingType::Property;
	Binding.bIsBound = true;
	if (Pin)
	{
		Pin->BreakAllPinLinks(true);
	}
	Map->Add(Key, Binding);
	ShowPin(Anim, Name, false);
	// Fills the types of the binding
	Anim->ReconstructNode();
	return true;
}

void FClaireonAnimNodeText::ShowPin(UEdGraphNode* Node, const FString& Name, bool bOnlyPoses)
{
	UAnimGraphNode_Base* Anim = Cast<UAnimGraphNode_Base>(Node);
	const FName Pin(*Name);
	if (!Anim || Anim->FindPin(Pin, EGPD_Input) || Anim->FindPin(Pin, EGPD_Output))
	{
		return;
	}
	const FName Base = BaseName(Name);
	const FArrayProperty* Array = FindFProperty<FArrayProperty>(Anim->GetFNodeType(), Base);
	UAnimGraphNode_LayeredBoneBlend* Layered = Cast<UAnimGraphNode_LayeredBoneBlend>(Anim);
	const bool bBlend = Array && Anim->IsA<UAnimGraphNode_BlendListBase>() && !Anim->IsA<UAnimGraphNode_BlendListByEnum>() && Pin.GetNumber() > 0 && Pin.GetNumber() < 64;
	while (bBlend && FScriptArrayHelper(Array, Array->ContainerPtrToValuePtr<void>(Anim->GetFNode())).Num() < Pin.GetNumber())
	{
		Anim->Modify();
		if (Layered)
		{
			Layered->AddPinToBlendByFilter();
			continue;
		}
		static_cast<FAnimNode_BlendListBase*>(Anim->GetFNode())->AddPose();
		Anim->ReconstructNode();
	}
	const FArrayProperty* Custom = FindFProperty<FArrayProperty>(Anim->GetClass(), TEXT("CustomPinProperties"));
	if (Custom && !Array)
	{
		for (FOptionalPinFromProperty& Optional : *Custom->ContainerPtrToValuePtr<TArray<FOptionalPinFromProperty>>(Anim))
		{
			if (Optional.PropertyName == Pin && !Optional.bShowPin)
			{
				Anim->Modify();
				Optional.bShowPin = true;
				Anim->ReconstructNode();
				return;
			}
		}
	}
	for (int32 Index = 0; Index < Anim->ShowPinForProperties.Num() && !bOnlyPoses; ++Index)
	{
		const FOptionalPinFromProperty& Optional = Anim->ShowPinForProperties[Index];
		if (Optional.PropertyName == Base && !Optional.bShowPin && Optional.bCanToggleVisibility)
		{
			Anim->Modify();
			Anim->SetPinVisibility(true, Index);
			return;
		}
	}
}
