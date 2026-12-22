// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonPropertyUtils.h"
#include "ClaireonNameResolver.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "Internationalization/TextNamespaceUtil.h"
#include "Internationalization/TextPackageNamespaceUtil.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

FString FClaireonPropertyText::Write(const UObject* Object, const FString& Indent, const TSet<FName>& Skip)
{
	FString Out;
	const UObject* Defaults = Object->GetArchetype();
	for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Edit) || It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) || Skip.Contains(It->GetFName()) || It->Identical_InContainer(Object, Defaults, 0, PPF_DeepComparison))
		{
			continue;
		}
		// A value the object takes from somewhere else, as the font of a text with a style
		if (!Object->CanEditChange(*It))
		{
			continue;
		}
		WriteProperty(*It, It->GetName(), It->ContainerPtrToValuePtr<void>(Object), It->ContainerPtrToValuePtr<void>(Defaults), Object, Indent, Out);
	}
	return Out;
}

FString FClaireonPropertyText::WriteStruct(const UScriptStruct* Struct, const void* Data, const UObject* Owner, const FString& Indent, const TSet<FName>& Skip, const UStruct* Shadow, const FString& ShadowPrefix)
{
	FString Out;
	const FStructOnScope Defaults(Struct);
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) && !Skip.Contains(It->GetFName()) && !It->Identical_InContainer(Data, Defaults.GetStructMemory(), 0, PPF_DeepComparison))
		{
			const bool bShadowed = Shadow && Shadow->FindPropertyByName(It->GetFName());
			WriteProperty(*It, (bShadowed ? ShadowPrefix : FString()) + It->GetName(), It->ContainerPtrToValuePtr<void>(Data), It->ContainerPtrToValuePtr<void>(Defaults.GetStructMemory()), Owner, Indent, Out);
		}
	}
	return Out;
}

void FClaireonPropertyText::WriteValue(const FProperty* Property, const FString& Path, const void* Value, const UObject* Owner, const FString& Indent, FString& Out)
{
	if (Property->IsA<FArrayProperty>() || Property->IsA<FSetProperty>())
	{
		FString Text;
		Property->ExportTextItem_Direct(Text, Value, nullptr, const_cast<UObject*>(Owner), PPF_None);
		Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *Path, *Text);
		return;
	}
	WriteProperty(Property, Path, Value, nullptr, Owner, Indent, Out);
}

void FClaireonPropertyText::WriteProperty(const FProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out)
{
	const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
	if (ObjectProperty && Property->HasAnyPropertyFlags(CPF_InstancedReference))
	{
		// An object that lives inside this one, its own properties follow with their path
		const UObject* Inner = ObjectProperty->GetObjectPropertyValue(Value);
		Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *Path, Inner ? *Inner->GetClass()->GetPathName() : TEXT("None"));
		for (TFieldIterator<FProperty> It(Inner ? Inner->GetClass() : nullptr); Inner && It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) && !It->Identical_InContainer(Inner, Inner->GetArchetype(), 0, PPF_DeepComparison))
			{
				WriteProperty(*It, Path + TEXT(".") + It->GetName(), It->ContainerPtrToValuePtr<void>(Inner), It->ContainerPtrToValuePtr<void>(Inner->GetArchetype()), Inner, Indent, Out);
			}
		}
		return;
	}
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	if (StructProperty && StructProperty->Struct == FBlackboardKeySelector::StaticStruct())
	{
		// Nodes fill the other members on their own, only the key is a choice
		const FName Key = static_cast<const FBlackboardKeySelector*>(Value)->SelectedKeyName;
		if (!Default || Key != static_cast<const FBlackboardKeySelector*>(Default)->SelectedKeyName)
		{
			Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *Path, *Key.ToString());
		}
		return;
	}

	const FTextProperty* TextProperty = CastField<FTextProperty>(Property);
	if (TextProperty && !TextProperty->GetPropertyValue(Value).IsFromStringTable())
	{
		// The localization key stays with the property, only the words are shown
		const FString Source = TextProperty->GetPropertyValue(Value).ToString();
		Out += FString::Printf(TEXT("%s%s = \"%s\"\n"), *Indent, *Path, *Source.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")));
		return;
	}

	FString Text;
	const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
	// Elements compare with their own defaults, not with the default array
	Property->ExportTextItem_Direct(Text, Value, ArrayProperty || Property->IsA<FMapProperty>() || Property->IsA<FSetProperty>() ? nullptr : Default, const_cast<UObject*>(Owner), PPF_None);
	if (ArrayProperty && (Text.Len() > 160 || ArrayProperty->Inner->HasAnyPropertyFlags(CPF_InstancedReference)))
	{
		const FStructProperty* InnerStruct = CastField<FStructProperty>(ArrayProperty->Inner);
		const FStructOnScope StructDefault(InnerStruct ? InnerStruct->Struct.Get() : nullptr);
		FScriptArrayHelper Array(ArrayProperty, Value);
		for (int32 Index = 0; Index < Array.Num(); ++Index)
		{
			WriteProperty(ArrayProperty->Inner, FString::Printf(TEXT("%s[%d]"), *Path, Index), Array.GetRawPtr(Index), StructDefault.GetStructMemory(), Owner, Indent, Out);
		}
		return;
	}
	// Behavior Tree values that can come from a blackboard key: only the part in use
	if (StructProperty && StructProperty->Struct->GetName().StartsWith(TEXT("ValueOrBBKey_")) && !Text.Contains(TEXT("Key=")) && Text.RemoveFromStart(TEXT("(DefaultValue=")))
	{
		Text.RemoveFromEnd(TEXT(")"));
	}
	int32 Quote = INDEX_NONE;
	if (Property->IsA<FObjectPropertyBase>() && Text.FindChar(TEXT('\''), Quote))
	{
		Text = Text.Mid(Quote + 1).LeftChop(1);
	}
	if (Property->IsA<FStrProperty>())
	{
		Text = TEXT("\"") + Text.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")) + TEXT("\"");
	}
	if (Property->IsA<FNameProperty>() && Text.TrimStartAndEnd() != Text)
	{
		Text = TEXT("\"") + Text + TEXT("\"");
	}
	const bool bNumbers = Property->IsA<FFloatProperty>() || Property->IsA<FDoubleProperty>() || (StructProperty && !Text.Contains(TEXT("\"")) && !Text.Contains(TEXT("/")));
	Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *Path, bNumbers ? *ShortNumbers(Text) : *Text);
}

FString FClaireonPropertyText::ShortNumbers(const FString& Text)
{
	FString Out;
	for (int32 Index = 0; Index < Text.Len();)
	{
		int32 End = Index;
		int32 Dot = INDEX_NONE;
		while (End < Text.Len() && (FChar::IsDigit(Text[End]) || (Text[End] == TEXT('.') && Dot == INDEX_NONE && End > Index)))
		{
			Dot = Text[End] == TEXT('.') ? End : Dot;
			++End;
		}
		if (End == Index)
		{
			Out.AppendChar(Text[Index++]);
			continue;
		}
		int32 Last = End;
		while (Dot != INDEX_NONE && Last > Dot && (Text[Last - 1] == TEXT('0') || Last - 1 == Dot))
		{
			--Last;
		}
		Out += Text.Mid(Index, Last - Index);
		Index = End;
	}
	return Out;
}

int32 FClaireonPropertyText::FindOperator(const FString& Line)
{
	// Names of Blueprint variables can have spaces, a node line never has the sign
	int32 Index = INDEX_NONE;
	int32 Quote = INDEX_NONE;
	if (!Line.FindChar(TEXT('='), Index) || (Line.FindChar(TEXT('"'), Quote) && Quote < Index))
	{
		return INDEX_NONE;
	}
	Index -= Index > 0 && Line[Index - 1] == TEXT('+') ? 1 : 0;
	return Line.Left(Index).TrimEnd().IsEmpty() ? INDEX_NONE : Index;
}

bool FClaireonPropertyText::IsAssignment(const FString& Line)
{
	return FindOperator(Line) != INDEX_NONE;
}

FString FClaireonPropertyText::CleanLine(const FString& Line)
{
	bool bQuoted = false;
	for (int32 Index = 0; Index < Line.Len(); ++Index)
	{
		bQuoted = Line[Index] == TEXT('"') ? !bQuoted : bQuoted;
		// '#id' is a node, a comment has a space after the sign
		const bool bComment = Line[Index] == TEXT('#') && !bQuoted && (Index == 0 || FChar::IsWhitespace(Line[Index - 1])) && (Index + 1 == Line.Len() || FChar::IsWhitespace(Line[Index + 1]));
		if (bComment)
		{
			return Line.Left(Index).TrimEnd();
		}
	}
	return Line.TrimEnd();
}

bool FClaireonPropertyText::Apply(UObject* Object, const FString& Line, FString& OutError)
{
	if (Line.StartsWith(TEXT("del ")))
	{
		FString Path = Line.Mid(4).TrimStartAndEnd();
		int32 Open = INDEX_NONE;
		if (!Path.EndsWith(TEXT("]")) || !Path.FindLastChar(TEXT('['), Open))
		{
			OutError = FString::Printf(TEXT("property '%s' needs an index, like 'del Items[2]'"), *Path);
			return false;
		}
		return ClaireonPropertyUtils::RemoveArrayElement(Object, Path.Left(Open), FCString::Atoi(*Path.Mid(Open + 1)), OutError);
	}

	const int32 Operator = FindOperator(Line);
	if (Operator == INDEX_NONE)
	{
		OutError = FString::Printf(TEXT("'%s' is not expected here, a value line is 'Name = value'"), *Line);
		return false;
	}
	bool bAdd = Line.Mid(Operator, 1) == TEXT("+");
	FString Path = Line.Left(Operator).TrimEnd();
	FString Value = Line.Mid(Operator + (bAdd ? 2 : 1)).TrimStartAndEnd();

	// Items[N] with N one past the end adds an element, so the text that was read can be written to an empty array
	int32 Open = INDEX_NONE;
	void* Container = nullptr;
	FString Ignored;
	if (!bAdd && Path.EndsWith(TEXT("]")) && Path.FindLastChar(TEXT('['), Open))
	{
		const FArrayProperty* Array = CastField<FArrayProperty>(ClaireonPropertyUtils::ResolvePropertyByPath(Object, Path.Left(Open), Container, Ignored));
		if (Array && FScriptArrayHelper(Array, Array->ContainerPtrToValuePtr<void>(Container)).Num() == FCString::Atoi(*Path.Mid(Open + 1)))
		{
			bAdd = true;
			Path.LeftInline(Open);
		}
	}

	UObject* Owner = Object;
	const FProperty* Property = ClaireonPropertyUtils::ResolvePropertyByPath(Object, Path, Container, OutError, &Owner);
	if (!Property)
	{
		if (!Path.Contains(TEXT(".")) && !Path.Contains(TEXT("[")))
		{
			TArray<FString> Names;
			for (TFieldIterator<FProperty> It(Object->GetClass()); It && Names.Num() < 40; ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_Edit))
				{
					Names.Add(It->GetName());
				}
			}
			OutError += TEXT(". Properties: ") + FString::Join(Names, TEXT(", "));
		}
		return false;
	}
	const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
	if (bAdd && !ArrayProperty)
	{
		OutError = FString::Printf(TEXT("property '%s' is not an array, use '='"), *Path);
		return false;
	}
	const bool bElement = Path.EndsWith(TEXT("]"));
	const FProperty* Leaf = bAdd ? ArrayProperty->Inner : Property;

	const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Leaf);
	if (ObjectProperty && Leaf->HasAnyPropertyFlags(CPF_InstancedReference) && Value != TEXT("None"))
	{
		ClaireonNameResolver::FNameResolveResult Found;
		UClass* Class = ClaireonNameResolver::ResolveClassName(Value, ObjectProperty->PropertyClass, Found);
		if (!Class)
		{
			OutError = FString::Printf(TEXT("class '%s' for property '%s': %s"), *Value, *Path, *Found.Error);
			return false;
		}
		if (bAdd)
		{
			return ClaireonPropertyUtils::CreateInstancedArrayElement(Object, Class, Path, OutError) != nullptr;
		}
		void* ValuePtr = bElement ? Container : Property->ContainerPtrToValuePtr<void>(Container);
		const UObject* Current = ObjectProperty->GetObjectPropertyValue(ValuePtr);
		if (Current && Current->GetClass() == Class)
		{
			return true;
		}
		if (bElement)
		{
			Object->PreEditChange(nullptr);
			ObjectProperty->SetObjectPropertyValue(ValuePtr, NewObject<UObject>(Owner, Class, NAME_None, RF_Transactional));
			Object->PostEditChange();
			return true;
		}
		return ClaireonPropertyUtils::SetInstancedSubObject(Object, Class, Path, OutError) != nullptr;
	}

	if ((Leaf->IsA<FStrProperty>() || Leaf->IsA<FNameProperty>() || Leaf->IsA<FTextProperty>()) && Value.Len() > 1 && Value.StartsWith(TEXT("\"")) && Value.EndsWith(TEXT("\"")))
	{
		Value = Value.Mid(1, Value.Len() - 2);
	}
	if (Leaf->IsA<FStrProperty>())
	{
		Value.ReplaceInline(TEXT("\\n"), TEXT("\n"));
	}
	if (const FTextProperty* TextProperty = bAdd || bElement || Value.Contains(TEXT("LOCTEXT(")) || Value.StartsWith(TEXT("LOCTABLE(")) ? nullptr : CastField<FTextProperty>(Leaf))
	{
		// New words under the key the property has, or under a new one, so they can be translated
		Value.ReplaceInline(TEXT("\\n"), TEXT("\n"));
		void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Container);
		const FText Current = TextProperty->GetPropertyValue(ValuePtr);
		if (Current.ToString().Replace(TEXT("\r"), TEXT("")) == Value)
		{
			return true;
		}
		const FString Key = FTextInspector::GetKey(Current).Get(FString());
		const FString Space = TextNamespaceUtil::BuildFullNamespace(FString(), TextNamespaceUtil::EnsurePackageNamespace(Object), true);
		TextProperty->SetPropertyValue(ValuePtr, FText::AsLocalizable_Advanced(Space, Key.IsEmpty() || Current.IsFromStringTable() ? FGuid::NewGuid().ToString() : Key, Value));
		Object->PostEditChange();
		return true;
	}
	const FStructProperty* StructProperty = CastField<FStructProperty>(Leaf);
	if (StructProperty && !Value.StartsWith(TEXT("(")))
	{
		if (StructProperty->Struct == FBlackboardKeySelector::StaticStruct())
		{
			Value = FString::Printf(TEXT("(SelectedKeyName=\"%s\")"), *Value.Replace(TEXT("\""), TEXT("")));
		}
		else if (StructProperty->Struct->GetName().StartsWith(TEXT("ValueOrBBKey_")))
		{
			Value = FString::Printf(TEXT("(DefaultValue=%s)"), *Value);
		}
	}
	return bAdd ? ClaireonPropertyUtils::AddArrayElement(Object, Path, Value, OutError) : ClaireonPropertyUtils::WritePropertyByPath(Object, Path, Value, OutError);
}
