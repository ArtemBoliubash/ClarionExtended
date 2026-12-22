// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonPropertyUtils.h"
#include "ClaireonNameResolver.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "Internationalization/TextNamespaceUtil.h"
#include "Internationalization/TextPackageNamespaceUtil.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

FString FClaireonPropertyText::Write(const UObject* Object, const FString& Indent, const TSet<FName>& Skip, const UObject* Defaults)
{
	FString Out;
	Defaults = Defaults ? Defaults : Object->GetArchetype();
	for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
	{
		// Not a value the object takes from somewhere else, as the font of a text with a style
		if (!Skip.Contains(It->GetFName()) && Object->CanEditChange(*It))
		{
			WriteMember(*It, It->GetName(), Object, Defaults, Object, Indent, Out);
		}
	}
	return Out;
}

FString FClaireonPropertyText::WriteStruct(const UScriptStruct* Struct, const void* Data, const UObject* Owner, const FString& Indent, const TSet<FName>& Skip, const UStruct* Shadow, const FString& ShadowPrefix)
{
	FString Out;
	const FStructOnScope Defaults(Struct);
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		if (!Skip.Contains(It->GetFName()))
		{
			const bool bShadowed = Shadow && Shadow->FindPropertyByName(It->GetFName());
			WriteMember(*It, (bShadowed ? ShadowPrefix : FString()) + MemberName(*It), Data, Defaults.GetStructMemory(), Owner, Indent, Out);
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

void FClaireonPropertyText::WriteMember(const FProperty* Property, const FString& Path, const void* Container, const void* Default, const UObject* Owner, const FString& Indent, FString& Out)
{
	if (!IsShown(Property))
	{
		return;
	}
	for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
	{
		if (!Property->Identical_InContainer(Container, Default, Index, PPF_DeepComparison))
		{
			WriteProperty(Property, Property->ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *Path, Index) : Path, Property->ContainerPtrToValuePtr<void>(Container, Index), Property->ContainerPtrToValuePtr<void>(Default, Index), Owner, Indent, Out);
		}
	}
}

bool FClaireonPropertyText::IsShown(const FProperty* Property)
{
	if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
	{
		return false;
	}
	if (Property->HasAnyPropertyFlags(CPF_Edit))
	{
		return true;
	}
	const FArrayProperty* Array = CastField<FArrayProperty>(Property);
	const FObjectProperty* Object = CastField<FObjectProperty>(Array ? Array->Inner : Property);
	if (!Object || !Object->HasAnyPropertyFlags(CPF_InstancedReference) || Property->HasMetaData(TEXT("ObjectTreeGraphHidden")))
	{
		return false;
	}
	for (const UClass* Class = Property->GetOwnerClass(); Class; Class = Class->GetSuperClass())
	{
		for (const FImplementedInterface& Interface : Class->Interfaces)
		{
			if (Interface.Class && Interface.Class->GetFName() == TEXT("ObjectTreeGraphObject"))
			{
				return true;
			}
		}
	}
	return false;
}

bool FClaireonPropertyText::IsCameraParameter(const FStructProperty* Property)
{
	return Property && Property->Struct->FindPropertyByName(TEXT("VariableID")) && Property->Struct->FindPropertyByName(TEXT("Variable"));
}

void FClaireonPropertyText::WriteProperty(const FProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out)
{
	const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
	if (ObjectProperty && Property->HasAnyPropertyFlags(CPF_InstancedReference))
	{
		// An object that lives inside this one, its own properties follow with their path
		const UObject* Inner = ObjectProperty->GetObjectPropertyValue(Value);
		const UClass* Class = Inner ? Inner->GetClass() : nullptr;
		const bool bShort = Class && Class->HasAnyClassFlags(CLASS_Native) && FindFirstObject<UClass>(*Class->GetName(), EFindFirstObjectOptions::NativeFirst) == Class;
		Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *Path, bShort ? *Class->GetName() : Class ? *Class->GetPathName() : TEXT("None"));
		for (TFieldIterator<FProperty> It(Inner ? Inner->GetClass() : nullptr); Inner && It; ++It)
		{
			WriteMember(*It, Path + TEXT(".") + It->GetName(), Inner, Inner->GetArchetype(), Inner, Indent, Out);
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

	if (IsCameraParameter(StructProperty))
	{
		// The build of the camera fills the other members
		for (const TCHAR* Name : {TEXT("Value"), TEXT("Variable")})
		{
			const FProperty* Member = StructProperty->Struct->FindPropertyByName(Name);
			const void* MemberDefault = Member && Default ? Member->ContainerPtrToValuePtr<void>(Default) : nullptr;
			if (Member && !Member->Identical(Member->ContainerPtrToValuePtr<void>(Value), MemberDefault))
			{
				WriteProperty(Member, Member->IsA<FObjectProperty>() ? Path + TEXT(".Variable") : Path, Member->ContainerPtrToValuePtr<void>(Value), MemberDefault, Owner, Indent, Out);
			}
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

	const bool bProvider = StructProperty && StructProperty->Struct->GetName().StartsWith(TEXT("AIDataProvider")) && StructProperty->Struct->FindPropertyByName(TEXT("DefaultValue"));
	if (bProvider && !HasInner(Property, Value))
	{
		// A value of an environment query that nothing is bound to
		const FProperty* Plain = StructProperty->Struct->FindPropertyByName(TEXT("DefaultValue"));
		const void* PlainDefault = Default ? Plain->ContainerPtrToValuePtr<void>(Default) : nullptr;
		if (!PlainDefault || !Plain->Identical(Plain->ContainerPtrToValuePtr<void>(Value), PlainDefault))
		{
			WriteProperty(Plain, Path, Plain->ContainerPtrToValuePtr<void>(Value), PlainDefault, Owner, Indent, Out);
		}
		return;
	}
	if (StructProperty && HasInner(Property, Value))
	{
		WriteMembers(StructProperty, Path, Value, Default, Owner, Indent, Out);
		return;
	}

	FString Text;
	const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
	// Elements compare with their own defaults, not with the default array
	Property->ExportTextItem_Direct(Text, Value, ArrayProperty || Property->IsA<FMapProperty>() || Property->IsA<FSetProperty>() ? nullptr : Default, const_cast<UObject*>(Owner), PPF_None);
	// 'Name_2_<32 hex digits>=' is a member of a user struct
	bool bIds = false;
	for (int32 Index = 33; Index < Text.Len() && !bIds; ++Index)
	{
		int32 First = Text[Index] == TEXT('=') ? Index - 1 : INDEX_NONE;
		while (First > Index - 33 && FChar::IsHexDigit(Text[First]))
		{
			--First;
		}
		bIds = First == Index - 33 && Text[First] == TEXT('_');
	}
	if (bIds)
	{
		TMap<FString, FString> Names;
		TSet<const UStruct*> Visited;
		CollectMemberNames(Property, Visited, Names);
		for (const TPair<FString, FString>& Name : Names)
		{
			Text.ReplaceInline(*(Name.Key + TEXT("=")), *(Name.Value + TEXT("=")), ESearchCase::CaseSensitive);
		}
	}
	if (StructProperty && Text.Len() > 160 && !Path.EndsWith(TEXT("]")) && CanSplit(StructProperty, Value, Default))
	{
		WriteMembers(StructProperty, Path, Value, Default, Owner, Indent, Out);
		return;
	}
	if (ArrayProperty && (Text.Len() > 160 || ArrayProperty->Inner->HasAnyPropertyFlags(CPF_InstancedReference) || HasInner(Property, Value)))
	{
		const FStructProperty* InnerStruct = CastField<FStructProperty>(ArrayProperty->Inner);
		const FStructOnScope StructDefault(InnerStruct ? InnerStruct->Struct.Get() : nullptr);
		FScriptArrayHelper Array(ArrayProperty, Value);
		if (Default && FScriptArrayHelper(ArrayProperty, Default).Num() > 0)
		{
			// Lines only add to what a new object has
			Out += FString::Printf(TEXT("%s%s = ()\n"), *Indent, *Path);
		}
		for (int32 Index = 0; Index < Array.Num(); ++Index)
		{
			WriteProperty(ArrayProperty->Inner, FString::Printf(TEXT("%s[%d]"), *Path, Index), Array.GetRawPtr(Index), StructDefault.GetStructMemory(), Owner, Indent, Out);
		}
		return;
	}
	const FMapProperty* MapProperty = CastField<FMapProperty>(Property);
	if (MapProperty && (Text.Len() > 160 || HasInner(Property, Value)))
	{
		FScriptMapHelper Map(MapProperty, Value);
		bool bKeys = true;
		for (FScriptMapHelper::FIterator It(Map); It; ++It)
		{
			bKeys &= !KeyText(MapProperty, Map.GetKeyPtr(It)).IsEmpty();
		}
		if (bKeys && Default && FScriptMapHelper(MapProperty, Default).Num() > 0)
		{
			Out += FString::Printf(TEXT("%s%s = ()\n"), *Indent, *Path);
		}
		const FStructProperty* ValueStruct = CastField<FStructProperty>(MapProperty->ValueProp);
		const FStructOnScope StructDefault(ValueStruct ? ValueStruct->Struct.Get() : nullptr);
		for (FScriptMapHelper::FIterator It(Map); bKeys && It; ++It)
		{
			WriteProperty(MapProperty->ValueProp, FString::Printf(TEXT("%s[\"%s\"]"), *Path, *KeyText(MapProperty, Map.GetKeyPtr(It))), Map.GetValuePtr(It), StructDefault.GetStructMemory(), Owner, Indent, Out);
		}
		if (bKeys)
		{
			return;
		}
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

void FClaireonPropertyText::WriteMembers(const FStructProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out)
{
	const FStructOnScope Defaults(Property->Struct);
	const void* Base = Default ? Default : Defaults.GetStructMemory();
	const int32 Before = Out.Len();
	for (TFieldIterator<FProperty> It(Property->Struct); It; ++It)
	{
		WriteMember(*It, Path + TEXT(".") + MemberName(*It), Value, Base, Owner, Indent, Out);
	}
	if (Out.Len() == Before)
	{
		// The element is there with nothing changed in it
		Out += FString::Printf(TEXT("%s%s = ()\n"), *Indent, *Path);
	}
}

bool FClaireonPropertyText::HasInner(const FProperty* Property, const void* Value)
{
	if (const FObjectProperty* Object = CastField<FObjectProperty>(Property))
	{
		return Property->HasAnyPropertyFlags(CPF_InstancedReference) && Object->GetObjectPropertyValue(Value) != nullptr;
	}
	if (!Property->HasAnyPropertyFlags(CPF_ContainsInstancedReference))
	{
		return false;
	}
	if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
	{
		FScriptArrayHelper Elements(Array, Value);
		for (int32 Index = 0; Index < Elements.Num(); ++Index)
		{
			if (HasInner(Array->Inner, Elements.GetRawPtr(Index)))
			{
				return true;
			}
		}
	}
	if (const FMapProperty* Pairs = CastField<FMapProperty>(Property))
	{
		FScriptMapHelper Map(Pairs, Value);
		for (FScriptMapHelper::FIterator It(Map); It; ++It)
		{
			if (HasInner(Pairs->ValueProp, Map.GetValuePtr(It)))
			{
				return true;
			}
		}
	}
	const FStructProperty* Struct = CastField<FStructProperty>(Property);
	for (TFieldIterator<FProperty> It(Struct ? Struct->Struct.Get() : nullptr); Struct && It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) && HasInner(*It, It->ContainerPtrToValuePtr<void>(Value)))
		{
			return true;
		}
	}
	return false;
}

FString FClaireonPropertyText::KeyText(const FMapProperty* Property, const void* Key)
{
	FString Text;
	Property->KeyProp->ExportTextItem_Direct(Text, Key, nullptr, nullptr, PPF_None);
	for (const TCHAR Char : FString(TEXT("\"[]\n\\")))
	{
		int32 Found = INDEX_NONE;
		if (Text.FindChar(Char, Found))
		{
			return FString();
		}
	}
	return Text;
}

bool FClaireonPropertyText::CanSplit(const FStructProperty* Property, const void* Value, const void* Default)
{
	if (Property->Struct->StructFlags & STRUCT_ExportTextItemNative)
	{
		return false;
	}
	const FStructOnScope Defaults(Property->Struct);
	const void* Base = Default ? Default : Defaults.GetStructMemory();
	for (TFieldIterator<FProperty> It(Property->Struct); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Edit | CPF_Transient | CPF_Deprecated) && !It->Identical_InContainer(Value, Base, 0, PPF_DeepComparison))
		{
			return false;
		}
	}
	return true;
}

FString FClaireonPropertyText::MemberName(const FProperty* Property)
{
	const FString Name = Property->GetAuthoredName();
	for (const TCHAR Char : Name)
	{
		// Other signs would break a path
		if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT(' '))
		{
			return Property->GetName();
		}
	}
	return Name.IsEmpty() ? Property->GetName() : Name;
}

void FClaireonPropertyText::CollectMemberNames(const FProperty* Property, TSet<const UStruct*>& Visited, TMap<FString, FString>& Out)
{
	if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
	{
		CollectMemberNames(Array->Inner, Visited, Out);
	}
	else if (const FSetProperty* Set = CastField<FSetProperty>(Property))
	{
		CollectMemberNames(Set->ElementProp, Visited, Out);
	}
	else if (const FMapProperty* Map = CastField<FMapProperty>(Property))
	{
		CollectMemberNames(Map->KeyProp, Visited, Out);
		CollectMemberNames(Map->ValueProp, Visited, Out);
	}
	else if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
	{
		bool bKnown = false;
		Visited.Add(Struct->Struct, &bKnown);
		if (bKnown)
		{
			return;
		}
		for (TFieldIterator<FProperty> It(Struct->Struct); It; ++It)
		{
			const FString Name = MemberName(*It);
			if (Name != It->GetName())
			{
				Out.Add(It->GetName(), Name);
			}
			CollectMemberNames(*It, Visited, Out);
		}
	}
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
	int32 Index = 0;
	bool bKey = false;
	while (Index < Line.Len() && (bKey || Line[Index] != TEXT('=')))
	{
		// A map key in brackets can have any sign
		bKey = Line[Index] == TEXT('[') ? true : Line[Index] == TEXT(']') ? false : bKey;
		if (Line[Index] == TEXT('"') && !bKey)
		{
			return INDEX_NONE;
		}
		++Index;
	}
	if (Index == Line.Len())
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

bool FClaireonPropertyText::Apply(UObject* Object, const FString& Line, FString& OutError, bool bNotify)
{
	const FString Path = Line.StartsWith(TEXT("del ")) ? Line.Mid(4).TrimStart() : Line.StartsWith(TEXT("move ")) ? Line.Mid(5).TrimStart() : Line;
	int32 End = 0;
	while (End < Path.Len() && !FString(TEXT(".[=+")).Contains(Path.Mid(End, 1)))
	{
		++End;
	}
	FProperty* Member = ClaireonPropertyUtils::FindMember(Object->GetClass(), Path.Left(End).TrimEnd());
	const FProperty* Leaf = nullptr;
	if (!bNotify || !Member)
	{
		return Change(Object, Line, Leaf, OutError);
	}
	// An undo has to bring back the objects inside the asset that the path goes through too
	for (int32 Index = End; Index <= Path.Len(); ++Index)
	{
		const bool bEnd = Index == Path.Len() || FString(TEXT("=+")).Contains(Path.Mid(Index, 1));
		if (bEnd || Path[Index] == TEXT('.') || Path[Index] == TEXT('['))
		{
			UObject* Inner = nullptr;
			void* Container = nullptr;
			FString Ignored;
			if (ClaireonPropertyUtils::ResolvePropertyByPath(Object, Path.Left(Index).TrimEnd(), Container, Ignored, &Inner) && Inner && Inner != Object)
			{
				Inner->Modify();
			}
		}
		if (bEnd)
		{
			break;
		}
	}
	// As the details panel does it, the second call always follows the first one
	Object->PreEditChange(Member);
	const bool bOk = Change(Object, Line, Leaf, OutError);
	FPropertyChangedEvent Event(Leaf ? const_cast<FProperty*>(Leaf) : Member, EPropertyChangeType::ValueSet);
	Event.SetActiveMemberProperty(Member);
	Object->PostEditChangeProperty(Event);
	return bOk;
}

bool FClaireonPropertyText::Change(UObject* Object, const FString& Line, const FProperty*& OutLeaf, FString& OutError)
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
		void* Container = nullptr;
		if (CastField<FMapProperty>(ClaireonPropertyUtils::ResolvePropertyByPath(Object, Path.Left(Open), Container, OutError)))
		{
			return ClaireonPropertyUtils::SetMapKey(Object, Path.Left(Open), Path.Mid(Open + 1).LeftChop(1), /*bAdd=*/false, OutError);
		}
		return ClaireonPropertyUtils::RemoveArrayElement(Object, Path.Left(Open), FCString::Atoi(*Path.Mid(Open + 1)), OutError);
	}

	FString From;
	FString To;
	if (Line.StartsWith(TEXT("move ")) && Line.Mid(5).Split(TEXT("] to "), &From, &To))
	{
		void* Holder = nullptr;
		int32 Open = INDEX_NONE;
		From.FindLastChar(TEXT('['), Open);
		const FArrayProperty* Array = Open > 0 ? CastField<FArrayProperty>(ClaireonPropertyUtils::ResolvePropertyByPath(Object, From.Left(Open).TrimStart(), Holder, OutError)) : nullptr;
		const int32 Old = Open > 0 ? FCString::Atoi(*From.Mid(Open + 1)) : INDEX_NONE;
		const int32 New = FCString::Atoi(*To);
		if (!Array || !FScriptArrayHelper(Array, Array->ContainerPtrToValuePtr<void>(Holder)).IsValidIndex(FMath::Max(Old, New)) || FMath::Min(Old, New) < 0)
		{
			OutError = FString::Printf(TEXT("'%s' is not 'move Items[2] to 0' with places that the array has"), *Line);
			return false;
		}
		FScriptArrayHelper Values(Array, Array->ContainerPtrToValuePtr<void>(Holder));
		for (int32 Index = Old; Index != New; Index += New > Old ? 1 : -1)
		{
			Values.SwapValues(Index, Index + (New > Old ? 1 : -1));
		}
		OutLeaf = Array;
		return true;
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
	for (int32 Close = 0; Close < Path.Len(); ++Close)
	{
		if (Path[Close] != TEXT(']'))
		{
			continue;
		}
		Path.Left(Close).FindLastChar(TEXT('['), Open);
		const FProperty* Holder = Open > 0 ? ClaireonPropertyUtils::ResolvePropertyByPath(Object, Path.Left(Open), Container, Ignored) : nullptr;
		if (Holder && Holder->IsA<FMapProperty>() && !ClaireonPropertyUtils::SetMapKey(Object, Path.Left(Open), Path.Mid(Open + 1, Close - Open - 1), /*bAdd=*/true, OutError))
		{
			return false;
		}
		const FArrayProperty* Array = Close + 1 < Path.Len() ? CastField<FArrayProperty>(Holder) : nullptr;
		if (Array && Array->Inner->IsA<FStructProperty>() && FScriptArrayHelper(Array, Array->ContainerPtrToValuePtr<void>(Container)).Num() == FCString::Atoi(*Path.Mid(Open + 1)))
		{
			ClaireonPropertyUtils::AddArrayElement(Object, Path.Left(Open), FString(), Ignored);
		}
	}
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
	OutLeaf = Property;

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
			ObjectProperty->SetObjectPropertyValue(ValuePtr, NewObject<UObject>(Owner, Class, NAME_None, RF_Transactional));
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
		return true;
	}
	const FStructProperty* StructProperty = CastField<FStructProperty>(Leaf);
	if (!bAdd && IsCameraParameter(StructProperty) && !Value.StartsWith(TEXT("(Val")) && !Value.StartsWith(TEXT("(Var")))
	{
		return ClaireonPropertyUtils::WritePropertyByPath(Object, Path + TEXT(".Value"), Value, OutError, /*bNotify=*/false);
	}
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
		else if (StructProperty->Struct->GetName().StartsWith(TEXT("AIDataProvider")))
		{
			Value = FString::Printf(TEXT("(DefaultValue=%s,DataBinding=None)"), *Value);
		}
	}
	return bAdd ? ClaireonPropertyUtils::AddArrayElement(Object, Path, Value, OutError) : ClaireonPropertyUtils::WritePropertyByPath(Object, Path, Value, OutError, /*bNotify=*/false);
}

FString FClaireonPropertyText::BagTypeText(const FPropertyBagPropertyDesc& Desc)
{
	const UObject* Type = Desc.ValueTypeObject;
	FString Out = StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(Desc.ValueType)).ToLower();
	const bool bNamed = Desc.ValueType == EPropertyBagPropertyType::Enum || Desc.ValueType == EPropertyBagPropertyType::Struct || Desc.ValueType == EPropertyBagPropertyType::Object;
	if (Type)
	{
		const FString Name = Type->GetPathName().StartsWith(TEXT("/Script/")) ? Type->GetName() : Type->GetPathName();
		Out = bNamed ? Name : Out + TEXT(" ") + Name;
	}
	const EPropertyBagContainerType Container = Desc.ContainerTypes.GetFirstContainerType();
	return Out + (Container == EPropertyBagContainerType::Array ? TEXT("[]") : Container == EPropertyBagContainerType::Set ? TEXT("{}") : TEXT(""));
}

bool FClaireonPropertyText::ParseBagType(const FString& Text, FName Name, FPropertyBagPropertyDesc& Out, FString& OutError)
{
	FString Type = Text.TrimStartAndEnd();
	const EPropertyBagContainerType Container = Type.RemoveFromEnd(TEXT("[]")) ? EPropertyBagContainerType::Array : Type.RemoveFromEnd(TEXT("{}")) ? EPropertyBagContainerType::Set : EPropertyBagContainerType::None;
	const UEnum* Kinds = StaticEnum<EPropertyBagPropertyType>();
	FString Kind;
	FString Object;
	if (!Type.Split(TEXT(" "), &Kind, &Object))
	{
		Kind = Type;
	}
	Kind = Kind.Equals(TEXT("int"), ESearchCase::IgnoreCase) ? TEXT("int32") : *Kind;
	const int64 Value = Kinds->GetValueByNameString(Kind);
	if (Value != INDEX_NONE && Object.IsEmpty() && Value != static_cast<int64>(EPropertyBagPropertyType::None))
	{
		Out = FPropertyBagPropertyDesc(Name, Container, static_cast<EPropertyBagPropertyType>(Value));
		return true;
	}

	const FString ObjectName = Object.IsEmpty() ? Type : Object.TrimStart();
	const UObject* Found = nullptr;
	if (ObjectName.StartsWith(TEXT("/")))
	{
		Found = LoadObject<UObject>(nullptr, *ObjectName);
	}
	if (!Found && Object.IsEmpty())
	{
		Found = FindFirstObject<UScriptStruct>(*ObjectName, EFindFirstObjectOptions::NativeFirst);
		Found = Found ? Found : FindFirstObject<UEnum>(*ObjectName, EFindFirstObjectOptions::NativeFirst);
	}
	if (!Found)
	{
		ClaireonNameResolver::FNameResolveResult Result;
		Found = ClaireonNameResolver::ResolveClassName(ObjectName, UObject::StaticClass(), Result);
	}
	if (!Found || (!Object.IsEmpty() && Value == INDEX_NONE))
	{
		OutError = FString::Printf(TEXT("type '%s' not found, use bool, int32, float, name, string, a struct, an enum, a class, 'class Actor', or any of them with []"), *Type);
		return false;
	}
	const EPropertyBagPropertyType Resolved = !Object.IsEmpty() ? static_cast<EPropertyBagPropertyType>(Value)
		: Found->IsA<UScriptStruct>() ? EPropertyBagPropertyType::Struct
		: Found->IsA<UEnum>() ? EPropertyBagPropertyType::Enum : EPropertyBagPropertyType::Object;
	Out = FPropertyBagPropertyDesc(Name, Container, Resolved, Found);
	return true;
}
